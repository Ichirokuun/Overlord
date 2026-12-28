#include <std_include.hpp>
#include "roomscale_movement.hpp"
#include "roomscale_movement_policy.hpp"
#include "campaign/scripted_sequences.hpp"
#include "mounted_turret_policy.hpp"
#include "native_player_life.hpp"
#include "../head_pose_bridge.hpp"
#include "../settings.hpp"
#include "component/command.hpp"
#include "component/console.hpp"
#include "game/game.hpp"
#include "game/dvars.hpp"
#include "loader/component_loader.hpp"

namespace vr::gameplay::roomscale_movement
{
	namespace
	{
		using lane = game_view::roomscale_body::lane;
		// Step heights used by the CoD engine family; not read from this image.
		constexpr float standing_step = 18.f, prone_step = 10.f;
		// World solids and glass. Player clip often extends far above low cover,
		// where it would prevent the head from leaning over.
		constexpr int head_contents = 0x11;

		game::dvar_t* option{};
		std::atomic_bool alive{true}, on_ground{true};
		std::array<std::atomic_uint64_t, 2> moves{}, blocks{}, ledges{}, restraints{};

		bool permitted(const game::playerState_s* ps) noexcept
		{
			bool dead{};
			return player_life::read(ps, dead) && !dead && !(ps->pm_flags & (game::PMF_MANTLE | game::PMF_LADDER)) &&
				!mounted::attached(static_cast<unsigned>(ps->e_flags)) && !sequences::owns_body(ps);
		}

		bool valid_bounds(const game::Bounds& bounds) noexcept
		{
			for (unsigned i = 0; i < 3; ++i)
				if (!std::isfinite(bounds.midPoint[i]) || !std::isfinite(bounds.halfSize[i]) ||
					bounds.halfSize[i] <= 0 || bounds.halfSize[i] > 128.f) return false;
			return true;
		}
	}

	bool grounded() noexcept { return on_ground.load(std::memory_order_relaxed); }

	void apply(game::pmove_t* pm, const bool grounded) noexcept
	{
		const bool following = alive.load(std::memory_order_relaxed) && option && option->current.enabled;
		head_pose_bridge::set_body_following(following);
		// 0 is client prediction and 1 the server. The caller has already excluded
		// path-node generation, which uses a temporary state with handler 0.
		if (!pm || !pm->ps || pm->handler < 0 || pm->handler > 1) return;
		if (pm->handler == 0) on_ground.store(grounded, std::memory_order_relaxed);
		auto* ps = pm->ps;
		const auto which = pm->handler == 1 ? lane::server : lane::client;
		const int time = pm->cmd.serverTime;
		head_pose_bridge::body_step step;
		if (!following || !permitted(ps) || !valid_bounds(pm->bounds) ||
			!head_pose_bridge::prepare_body_step(time, which, step))
		{
			head_pose_bridge::hold_body_step(time, which);
			return;
		}

		const auto trace = [pm](vec from, vec to, const game::Bounds& bounds, int contents)
		{
			game::trace_t hit{};
			game::PM_playerTrace(pm, &hit, from.data(), to.data(), &bounds, 0, contents);
			return sweep_hit{hit.fraction, {hit.normal[0], hit.normal[1], hit.normal[2]}, hit.startsolid, hit.allsolid};
		};
		request in;
		in.origin = {ps->origin[0], ps->origin[1], ps->origin[2]};
		in.residual = step.residual_units;
		in.units_per_meter = step.units_per_meter;
		in.head_height = ps->viewHeightCurrent + step.head_height_units;
		in.capsule_radius = pm->bounds.halfSize[0];
		in.capsule_height = pm->bounds.midPoint[2] + pm->bounds.halfSize[2];
		in.step_height = ps->pm_flags & game::PMF_PRONE ? prone_step : standing_step;
		in.grounded = grounded;
		const float radius = std::min(head_radius_meters * in.units_per_meter, in.capsule_radius * .5f);
		game::Bounds head_bounds{};
		for (auto& half : head_bounds.halfSize) half = radius;

		const auto out = resolve(in,
			[&](vec from, vec to) { return trace(from, to, pm->bounds, pm->tracemask); },
			[&](vec from, vec to) { return trace(from, to, head_bounds, pm->tracemask & head_contents); });
		// Commit first: a recenter or load during the sweep leaves the player alone.
		if (!head_pose_bridge::commit_body_step(time, which, step, out.consumed)) return;
		// Velocity stays native, so a physical step adds no bob, spread or footsteps.
		if (out.moved) for (unsigned i = 0; i < 3; ++i) ps->origin[i] = out.origin[i];

		const auto index = static_cast<std::size_t>(which);
		if (out.moved) moves[index].fetch_add(1, std::memory_order_relaxed);
		if (out.blocked) blocks[index].fetch_add(1, std::memory_order_relaxed);
		if (out.unsupported) ledges[index].fetch_add(1, std::memory_order_relaxed);
		if (out.restrained) restraints[index].fetch_add(1, std::memory_order_relaxed);
	}

	class component final : public component_interface
	{
		void post_unpack() override
		{
			option = dvars::register_bool(settings::roomscale_movement.name, settings::roomscale_movement.default_value,
				game::DVAR_FLAG_SAVED, "Move the player's collision with physical movement in the room");
			command::add("vr_roomscale_status", []
			{
				const auto head = head_pose_bridge::get_status();
				console::info("[VR roomscale] enabled=%d client/server moves=%llu/%llu blocked=%llu/%llu ledge=%llu/%llu restrained=%llu/%llu\n",
					option && option->current.enabled, moves[0].load(), moves[1].load(), blocks[0].load(), blocks[1].load(),
					ledges[0].load(), ledges[1].load(), restraints[0].load(), restraints[1].load());
				console::info("[VR roomscale] head_from_capsule_m=%.3f,%.3f body_offset_m=%.3f,%.3f\n",
					head.head_from_body_meters[0], head.head_from_body_meters[1],
					head.roomscale_body_meters[0], head.roomscale_body_meters[1]);
			});
		}
		void pre_destroy() override { alive = false; }
	};
}
REGISTER_COMPONENT(vr::gameplay::roomscale_movement::component)
