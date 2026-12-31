#include <std_include.hpp>
#include "player_head.hpp"
#include "lamp_shadow.hpp"
#include "player_body_policy.hpp"
#include "shadow_head.hpp"
#include "component/console.hpp"
#include "component/fastfiles.hpp"
#include "component/scene_models.hpp"
#include "component/scene_skeletal_model.hpp"
#include "component/scheduler.hpp"
#include "game/dvars.hpp"
#include "game/game.hpp"
#include "loader/component_loader.hpp"
#include <mutex>

namespace vr::gameplay::player_head
{
	namespace
	{
		using scene_models::skeletal_model;
		struct piece
		{
			std::unique_ptr<skeletal_model> model;
			shadow_head::rig rig;
			std::string name;
		};
		struct candidate { std::string name; game::XModel *model{}, *hair{}; int score{}; };

		game::dvar_t* model_override{};
		std::mutex mutex; // Everything below, shared by the asset owner, submission and status.
		std::array<piece, 2> pieces; // Head, hair.
		std::string chosen_for, rejections, rejected_skeletons;
		std::uint64_t submitted{};
		// Read by native preparation jobs. Set for exactly as long as the objects can be queued.
		std::array<std::atomic<const void*>, 2> hidden{};

		bool shadow_only(const void* object) noexcept
		{
			for (const auto& h : hidden) if (object == h.load(std::memory_order_acquire)) return true;
			return false;
		}

		std::string override_name()
		{
			const auto* name = model_override ? model_override->current.string : nullptr;
			return name ? name : "";
		}

		shadow_head::rig read_rig(const game::XModel& m)
		{
			shadow_head::rig out;
			// Composite models are assembled by native code into another skeleton.
			if (!m.numBones || m.numBones > 254 || !m.numRootBones || m.numRootBones > m.numBones || m.numCompositeModels ||
				(m.flags & 0x400) || !m.boneNames || !m.baseMat || (m.numBones > m.numRootBones && !m.parentList))
			{
				out.rejection = "unsupported model layout";
				return out;
			}
			std::array<shadow_head::bone_source, 254> bones{};
			for (int i = 0; i < m.numBones; ++i)
			{
				const auto* name = game::SL_ConvertToString(m.boneNames[i]);
				const auto& b = m.baseMat[i];
				bones[i] = {name ? name : "", i >= m.numRootBones ? i - m.parentList[i - m.numRootBones] : -1,
					{{b.quat[0], b.quat[1], b.quat[2], b.quat[3]}, {b.trans[0], b.trans[1], b.trans[2]}}};
			}
			return shadow_head::bind({bones.data(), m.numBones});
		}

		std::string describe(const game::XModel& m)
		{
			auto out = std::format("model={} bones={} roots={} composites={} flags={:#x}\n", m.name, m.numBones,
				m.numRootBones, m.numCompositeModels, static_cast<unsigned>(m.flags));
			if (!m.boneNames || !m.baseMat || (m.numBones > m.numRootBones && !m.parentList)) return out;
			for (int i = 0; i < m.numBones; ++i)
			{
				const auto* name = game::SL_ConvertToString(m.boneNames[i]);
				const auto& b = m.baseMat[i];
				out += std::format("{} {} parent={} at={:.2f},{:.2f},{:.2f}\n", i, name ? name : "?",
					i >= m.numRootBones ? i - m.parentList[i - m.numRootBones] : -1, b.trans[0], b.trans[1], b.trans[2]);
			}
			return out;
		}

		std::vector<candidate> find(const std::string& hands, const std::string& wanted)
		{
			std::vector<candidate> out;
			std::unordered_map<std::string, game::XModel*> hair;
			fastfiles::enum_assets(game::ASSET_TYPE_XMODEL, [&](const game::XAssetHeader header)
			{
				if (!header.model || !header.model->name) return;
				const std::string_view name{header.model->name};
				if (name.ends_with("_hair")) hair.emplace(name, header.model);
				else if (name == wanted || name.ends_with("_head") || name.starts_with("head_") || name.starts_with("h2_head_"))
					out.push_back({std::string(name), header.model});
			}, false);
			for (auto& c : out)
			{
				if (const auto own = hair.find(shadow_head::hair_name(c.name)); own != hair.end()) c.hair = own->second;
				const int mod = shadow_head::mod_head_score(hands, c.name, c.hair != nullptr);
				// Soldiers only when the mod has no usable head.
				c.score = c.name == wanted ? 10000 : mod ? 1000 + mod : player_body::native_head_score(hands, c.name);
			}
			std::erase_if(out, [](const candidate& c) { return !c.score; });
			std::sort(out.begin(), out.end(), [](const candidate& a, const candidate& b)
			{
				return a.score != b.score ? a.score > b.score : a.name < b.name;
			});
			return out;
		}
	}

	void retire(const bool drained)
	{
		std::array<piece, 2> old;
		{
			const std::lock_guard lock(mutex);
			old = std::exchange(pieces, {});
			chosen_for.clear();
		}
		if (!old[0].model) return;
		// Queued draws may still use the skeletons, and must stay hidden until then.
		if (!drained) game::R_SyncRenderThread();
		for (auto& h : hidden) h.store(nullptr, std::memory_order_release);
	}

	void refresh(const std::string& hands)
	{
		// Without a confirmed table the head would be drawn into the eyes.
		if (!scene_models::shadow_only_ready()) return;
		const auto wanted = override_name();
		const auto key = hands + '|' + wanted;
		{
			const std::lock_guard lock(mutex);
			if (chosen_for == key) return;
		}
		retire(false);
		std::array<piece, 2> next;
		std::string failures, details;
		int described{};
		const auto reject = [&](const game::XModel& m, const char* reason)
		{
			if (described++ >= 4) return;
			failures += std::format("{}{}: {}", failures.empty() ? "" : "; ", m.name, reason);
			details += describe(m);
		};
		const auto create = [&](piece& to, game::XModel& m, const shadow_head::rig& rig)
		{
			auto model = std::make_unique<skeletal_model>();
			if (!model->create(&m)) { reject(m, "native skeleton rejected"); return false; }
			to = {std::move(model), rig, m.name};
			return true;
		};
		if (wanted != "none") for (const auto& c : find(hands, wanted))
		{
			const auto rig = read_rig(*c.model);
			if (!rig.valid()) { reject(*c.model, rig.rejection); continue; }
			if (!create(next[0], *c.model, rig)) continue;
			if (!c.hair) break;
			const auto hair = read_rig(*c.hair);
			if (shadow_head::attaches(hair, rig)) (void)create(next[1], *c.hair, hair);
			else reject(*c.hair, hair.valid() ? "shares no bone with the head" : hair.rejection);
			break;
		}
		console::info("[VR body] Shadow head %s, hair %s\n", next[0].model ? next[0].name.c_str() : "none", next[1].model ? next[1].name.c_str() : "none");
		const std::lock_guard lock(mutex);
		for (std::size_t i = 0; i < next.size(); ++i)
			hidden[i].store(next[i].model ? next[i].model->object_ptr() : nullptr, std::memory_order_release);
		pieces = std::move(next);
		chosen_for = key;
		rejections = std::move(failures);
		rejected_skeletons = std::move(details);
	}

	void submit(const std::array<float, 3>& eye, const std::array<float, 3>& forward, const std::array<float, 3>& up,
		const float body_yaw, const std::array<float, 4>& chest_turn)
	{
		namespace head = shadow_head;
		const std::lock_guard lock(mutex);
		if (!pieces[0].model || !scene_models::shadow_only_ready()) return;
		const auto turns = head::follow(body_yaw, chest_turn, forward, up);
		// The skull's base is below and behind the eyes.
		const auto base_of_skull = head::detail::add(eye, head::detail::rotate(turns.of[head::head], {-3.f, 0.f, -3.5f}));
		const auto to = head::solve(pieces[0].rig, turns, pieces[0].rig.upright, head::head, base_of_skull, 1.f);
		for (auto& p : pieces)
		{
			std::array<head::joint, 254> joints{};
			if (!p.model || !head::pose(p.rig, to, 1.f, joints)) continue;
			std::array<game::DObjAnimMat, 254> bones{};
			for (unsigned i = 0; i < p.rig.count; ++i)
			{
				std::copy(joints[i].rotation.begin(), joints[i].rotation.end(), bones[i].quat);
				std::copy(joints[i].position.begin(), joints[i].position.end(), bones[i].trans);
				bones[i].transWeight = 2;
			}
			if (!p.model->submit({bones.data(), p.rig.count}, 0, 1.f, &eye)) continue;
			lamp_shadow::link(p.model->scene_object(), eye, 16.f);
			++submitted;
		}
	}

	std::string status()
	{
		const std::lock_guard lock(mutex);
		return std::format("player_head model={} hair={} override={} submitted={}\nplayer_head_rejections {}\n",
			pieces[0].model ? pieces[0].name : "none", pieces[1].model ? pieces[1].name : "none", override_name(), submitted,
			rejections.empty() ? "none" : rejections) + scene_models::shadow_only_status();
	}

	std::string skeletons()
	{
		const std::lock_guard lock(mutex);
		return rejected_skeletons;
	}

	class component final : public component_interface
	{
		void post_unpack() override
		{
			// The game's string table is not ready before the first main frame.
			scheduler::once([]
			{
				model_override = dvars::register_string("vr_shadowHead", "", game::DVAR_FLAG_NONE,
					"Loaded model to use as the head of the player's shadow; empty selects one automatically, none removes it");
			}, scheduler::pipeline::main);
			scene_models::on_suppress_primary_visibility(shadow_only);
		}
	};
}
REGISTER_COMPONENT(vr::gameplay::player_head::component)
