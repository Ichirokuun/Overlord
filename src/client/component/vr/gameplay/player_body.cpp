#include <std_include.hpp>
#include "player_body.hpp"
#include "player_body_pose.hpp"
#include "player_body_policy.hpp"
#include "player_head.hpp"
#include "lamp_shadow.hpp"
#include "empty_hands_native.hpp"
#include "hands/solved_arms_bridge.hpp"
#include "native_scripted_control.hpp"
#include "notebook_runtime.hpp"
#include "roomscale_movement.hpp"
#include "viewmodel_visibility.hpp"
#include "campaign/cliffhanger/physical.hpp"
#include "vehicles/runtime.hpp"
#include "../engine_stereo_sun_shadow.hpp"
#include "../first_person_size.hpp"
#include "../head_pose_bridge.hpp"
#include "../render_tuning.hpp"
#include "../settings.hpp"
#include "component/command.hpp"
#include "component/console.hpp"
#include "component/fastfiles.hpp"
#include "component/scene_models.hpp"
#include "component/scene_skeletal_model.hpp"
#include "component/scheduler.hpp"
#include "game/dvars.hpp"
#include "game/game.hpp"
#include "loader/component_loader.hpp"
#include <utils/io.hpp>
#include <mutex>

namespace vr::gameplay::player_body
{
	namespace
	{
		using clock = std::chrono::steady_clock;
		struct candidate { std::string name; game::XModel* model{}; int score{}; };

		game::dvar_t *enabled{}, *back_offset{}, *model_override{};
		std::atomic_bool alive{true};
		std::atomic<const char*> state{"no level loaded"};
		std::atomic_uint64_t submitted{}, rejected{};
		std::atomic_uint joined_arms{}; // Bit 0 left, bit 1 right.

		// Shared by the asset owner, the scene submission and status output.
		std::mutex mutex;
		std::unique_ptr<scene_models::skeletal_model> model;
		rig skeleton;
		animator motion;
		std::string model_name, chosen_for, rejections, skeletons; // Better matches which failed.
		weapons::viewmodel_visibility::trimmed_body sleeves; // Changes only while no body model exists.
		std::vector<std::string> loaded; // Suitable names, for vr_body_status.
		clock::time_point last_frame{};

		// Asset owner only.
		clock::time_point next_search{};

		bool wanted() noexcept
		{
			return alive.load(std::memory_order_relaxed) && enabled && enabled->current.enabled &&
				head_pose_bridge::get_status().enabled;
		}

		std::string selection_key()
		{
			const auto* chosen = model_override ? model_override->current.string : nullptr;
			return hands::empty_native::character_name() + '|' + (chosen ? chosen : "");
		}

		rig read_rig(const game::XModel& source)
		{
			rig out;
			// Composite models are assembled by native code into another skeleton.
			if (!source.numBones || source.numBones > out.bind.size() || source.numRootBones != 1 || source.numCompositeModels ||
				(source.flags & 0x400) || !source.boneNames || !source.parentList || !source.baseMat)
			{
				out.rejection = "unsupported model layout";
				return out;
			}
			std::array<bone_definition, 255> bones{};
			for (int i = 0; i < source.numBones; ++i)
			{
				const auto* name = game::SL_ConvertToString(source.boneNames[i]);
				const auto& b = source.baseMat[i];
				bones[i] = {name ? name : "", i ? i - source.parentList[i - 1] : -1,
					{{b.trans[0], b.trans[1], b.trans[2]}, {b.quat[0], b.quat[1], b.quat[2], b.quat[3]}}};
			}
			return bind_rig({bones.data(), source.numBones});
		}

		// The body, hands and weapons are part of the draw lists compared before
		// the second eye reuses the first eye's sun shadow map.
		std::string sun_shadow_status()
		{
			const auto sun = engine_stereo_sun_shadow::get_counters();
			return std::format("sun_shadow_reuse enabled={} first_eye={} reused={} drawn_again={} lists_differ={}\n",
				render_tuning::sun_shadow_reuse.load(std::memory_order_relaxed), sun.left, sun.skipped, sun.refused, sun.reject_right_mismatch);
		}

		// Under the native pose lock: draw the body with its trimmed sleeves.
		void show_trimmed(const void* object, const void* matrices, std::uint32_t epoch, float) noexcept
		{
			if (sleeves.ready)
				weapons::viewmodel_visibility::publish(object, matrices, epoch, sleeves.mask, weapons::part_visibility::skinned_groups);
		}

		std::string describe(const game::XModel& source)
		{
			auto out = std::format("model={} bones={} roots={} composites={} flags={:#x}\n", source.name, source.numBones,
				source.numRootBones, source.numCompositeModels, static_cast<unsigned>(source.flags));
			if (!source.boneNames || !source.parentList || !source.baseMat) return out;
			for (int i = 0; i < source.numBones; ++i)
			{
				const auto* name = game::SL_ConvertToString(source.boneNames[i]);
				const auto& b = source.baseMat[i];
				out += std::format("{} {} parent={} at={:.2f},{:.2f},{:.2f}\n", i, name ? name : "?",
					i >= source.numRootBones ? i - source.parentList[i - source.numRootBones] : -1, b.trans[0], b.trans[1], b.trans[2]);
			}
			return out;
		}

		std::vector<candidate> find_candidates(const std::string& hands_name)
		{
			std::vector<candidate> out;
			fastfiles::enum_assets(game::ASSET_TYPE_XMODEL, [&](const game::XAssetHeader header)
			{
				if (!header.model || !header.model->name) return;
				if (const int score = model_score(hands_name, header.model->name))
					out.push_back({header.model->name, header.model, score});
			}, false);
			std::sort(out.begin(), out.end(), [](const candidate& a, const candidate& b)
			{
				return a.score != b.score ? a.score > b.score : a.name < b.name;
			});
			return out;
		}

		void retire(const char* reason, const bool drained)
		{
			std::unique_ptr<scene_models::skeletal_model> old;
			{
				const std::lock_guard lock(mutex);
				old = std::move(model);
				motion.reset();
				skeleton = {};
				model_name.clear();
				chosen_for.clear();
				loaded.clear();
				state = reason;
			}
			player_head::retire(drained);
			// Queued draws may still use the skeleton. Zone unload already waits.
			if (old && !drained) game::R_SyncRenderThread();
		}

		void refresh()
		{
			if (!wanted() || !scene_models::ready() || !game::CL_IsCgameInitialized()) return;
			const auto now = clock::now();
			if (now < next_search) return;
			next_search = now + 1s;
			const auto hands_name = hands::empty_native::character_name();
			if (hands_name.empty()) return;
			const auto key = selection_key();
			bool replace{}, current{};
			{
				const std::lock_guard lock(mutex);
				replace = model != nullptr;
				current = replace && chosen_for == key;
			}
			if (current) { player_head::refresh(hands_name); return; }
			if (replace) retire("changing outfit", false);

			auto candidates = find_candidates(hands_name);
			std::vector<std::string> names;
			for (const auto& c : candidates) names.push_back(c.name);
			if (const auto* chosen = model_override ? model_override->current.string : nullptr; chosen && *chosen)
			{
				auto* asset = game::DB_FindXAssetHeader(game::ASSET_TYPE_XMODEL, chosen, 0).model;
				candidates.clear();
				if (asset && asset->name && std::string_view(asset->name) == chosen) candidates.push_back({chosen, asset, 1000});
			}
			auto starts = weapons::viewmodel_visibility::sleeve_starts(hands::empty_native::character_hands());
			for (auto& start : starts) if (start) *start *= first_person_size::value();
			std::string failures = candidates.empty() ? "no suitable model loaded" : "", details;
			int described{};
			const auto fail = [&](const candidate& c, const char* reason)
			{
				failures += std::format("{}{}: {}", failures.empty() ? "" : "; ", c.name, reason);
				if (described++ < 4) details += describe(*c.model);
			};
			for (const auto& c : candidates)
			{
				const auto bound = read_rig(*c.model);
				if (!bound.valid()) { fail(c, bound.rejection); continue; }
				{
					auto trimmed = weapons::viewmodel_visibility::prepare_trimmed_body(c.model, starts);
					const std::lock_guard lock(mutex);
					sleeves = std::move(trimmed);
				}
				auto created = std::make_unique<scene_models::skeletal_model>();
				if (!created->create(c.model, nullptr, show_trimmed)) { fail(c, "native skeleton rejected"); continue; }
				{
					const std::lock_guard lock(mutex);
					model = std::move(created);
					skeleton = bound;
					motion.reset();
					model_name = c.name;
					chosen_for = key;
					loaded = std::move(names);
					rejections = std::move(failures);
					skeletons = std::move(details);
					state = "ready";
				}
				console::info("[VR body] Using %s\n", c.name.c_str());
				return;
			}
			next_search = now + 5s;
			const std::lock_guard lock(mutex);
			loaded = std::move(names);
			rejections = std::move(failures);
			skeletons = std::move(details);
			state = "no usable body in this level";
		}

		// Native and scripted bodies, vehicles and remote cameras keep their own view.
		const char* hidden_reason(const game::playerState_s* ps, const head_pose_bridge::spatial_frame& view, const clock::time_point now)
		{
			if (!scripted_control::predicted_allowed()) return "script, turret or death owns the player";
			if (vehicles::presentation_allowed()) return "in a vehicle";
			if (cliffhanger_physical::independent_hands() || sequences::independent_hands(ps) || (ps->pm_flags & game::PMF_LADDER))
				return "climbing";
			if (equipment::special::notebook::camera_epoch()) return "remote camera";
			if (view.captured_at > now || now - view.captured_at > 150ms) return "tracking is stale";
			const auto& eye = view.head_position;
			const float height = eye[2] - ps->origin[2];
			if (std::hypot(eye[0] - ps->origin[0], eye[1] - ps->origin[1]) > 2 * view.units_per_meter ||
				height < 0 || height > 3 * view.units_per_meter) return "camera is away from the player";
			return nullptr;
		}

		void submit()
		{
			if (!wanted() || !game::CL_IsCgameInitialized()) return;
			const auto* ps = game::CG_GetPredictedPlayerState(0);
			const auto now = clock::now();
			head_pose_bridge::spatial_frame view;
			const char* hidden = !ps ? "no player" : !head_pose_bridge::get_spatial_frame(view) ? "no tracked camera" : hidden_reason(ps, view, now);

			const std::lock_guard lock(mutex);
			if (!model) return;
			if (hidden) { motion.reset(); state = hidden; return; }
			const auto anchor_view = head_pose_bridge::body_slots_frame(view);
			input in;
			in.eye = anchor_view.head_position;
			in.yaw = std::atan2(anchor_view.head_yaw_axis[0][1], anchor_view.head_yaw_axis[0][0]);
			in.floor = ps->origin[2];
			in.grounded = roomscale_movement::grounded();
			in.units_per_meter = view.units_per_meter;
			in.back_meters = back_offset ? back_offset->current.value : in.back_meters;
			const auto arms = hands::solved_arms_bridge::latest(view.generation, {view.world_origin, from_axis(view.world_yaw_axis)}, now);
			in.pull = sleeves.pull;
			joined_arms = 0;
			for (unsigned side = 0; side < 2; ++side)
			{
				in.arms[side] = {arms[side].valid, arms[side].shoulder, arms[side].elbow};
				if (joins(in.arms[side], in.units_per_meter)) joined_arms |= 1u << side;
			}
			in.dt = std::chrono::duration<float>(now - last_frame).count();
			last_frame = now;
			std::array<anchor, 255> pose{};
			if (!motion.update(skeleton, in, pose)) { ++rejected; state = "pose rejected"; return; }
			std::array<game::DObjAnimMat, 255> bones{};
			for (int i = 0; i < skeleton.count; ++i)
			{
				std::copy(pose[i].rotation.begin(), pose[i].rotation.end(), bones[i].quat);
				std::copy(pose[i].position.begin(), pose[i].position.end(), bones[i].trans);
				bones[i].transWeight = 2;
			}
			// No shadow suppression. Light the body from its middle: a sample at
			// the feet can lie inside the floor.
			const auto light = pose[skeleton.pelvis].position;
			if (!model->submit({bones.data(), static_cast<std::size_t>(skeleton.count)}, 0, 1.f, &light))
			{
				++rejected;
				state = "native skeleton not accepted";
				return;
			}
			lamp_shadow::link(model->scene_object(), light, 48.f);
			const auto chest_turn = normalize(multiply(pose[skeleton.chest].rotation, conjugate(skeleton.bind[skeleton.chest].rotation)));
			player_head::submit(view.head_position, view.head_forward, view.head_up, in.yaw, chest_turn);
			++submitted;
			state = "visible";
		}
	}

	std::string status()
	{
		const auto hands_name = hands::empty_native::character_name();
		const std::lock_guard lock(mutex);
		auto out = std::format("player_body enabled={} state={} model={} bones={} hands={} arms={} submitted={} rejected={}\nplayer_body_rejections {}\n",
			enabled && enabled->current.enabled, state.load(), model_name.empty() ? "none" : model_name, skeleton.count,
			hands_name.empty() ? "none" : hands_name, joined_arms.load(), submitted.load(), rejected.load(), rejections.empty() ? "none" : rejections);
		out += std::format("player_body_sleeves trimmed={} complete={} left={:.1f} right={:.1f} drawn_back={} {}\n",
			sleeves.ready, sleeves.complete, sleeves.ends[0], sleeves.ends[1], sleeves.pull[0] > 0, sleeves.note);
		out += "player_body_candidates";
		for (const auto& name : loaded) out += ' ' + name;
		return out + '\n';
	}

	class component final : public component_interface
	{
		void post_unpack() override
		{
			enabled = dvars::register_bool(settings::visible_body.name, settings::visible_body.default_value,
				game::DVAR_FLAG_SAVED, "Show the player's body and legs, with a shadow");
			back_offset = dvars::register_float("vr_bodyBackOffset", .12f, 0.f, .4f,
				game::DVAR_FLAG_SAVED, "Distance in metres from the eyes back to the visible body's shoulders");
			// A string default is interned immediately, and the game has not created its
			// string-table lock yet. The first main frame is also after the config is
			// read, so this diagnostic override is not saved.
			scheduler::once([]
			{
				model_override = dvars::register_string("vr_bodyModel", "",
					game::DVAR_FLAG_NONE, "Loaded model to use as the visible body; empty selects one automatically");
			}, scheduler::pipeline::main);
			scene_models::on_submit(submit);
			scheduler::loop(refresh, scheduler::pipeline::main);
			fastfiles::on_pre_unload([] { retire("no level loaded", true); next_search = {}; });
			command::add("vr_body_status", []
			{
				auto report = status() + player_head::status() + first_person_shadow::status() + lamp_shadow::status() + sun_shadow_status();
				console::info("%s", report.c_str());
				{
					const std::lock_guard lock(mutex);
					report += skeletons;
				}
				report += player_head::skeletons();
				report += hands::empty_native::shadow_report() + lamp_shadow::native_code();
				scheduler::once([report] { utils::io::write_file_atomic("minidumps/overlord-body.txt", report); }, scheduler::pipeline::async);
			});
		}
		void pre_destroy() override { alive = false; }
	};
}
REGISTER_COMPONENT(vr::gameplay::player_body::component)
