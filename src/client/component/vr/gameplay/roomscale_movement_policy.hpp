#pragma once
#include "climb_collision.hpp"

namespace vr::gameplay::roomscale_movement
{
	using hands::vec;
	using free_climb::sweep_hit;
	// Head sway and neck pivots stay inside the dead zone, so looking around does
	// not shuffle the capsule. It is much smaller than the native player radius.
	inline constexpr float dead_zone_meters = .1f;
	// The head may lean this far over cover the capsule cannot cross.
	inline constexpr float max_lean_meters = .7f;
	inline constexpr float max_step_meters = 1.f;
	inline constexpr float head_radius_meters = .12f;
	inline constexpr float skin = .125f, walkable_normal = .7f;

	struct request
	{
		vec origin{};   // Native capsule origin, at the feet.
		vec residual{}; // Horizontal head displacement from the capsule axis, game units.
		float units_per_meter{};
		float head_height{}; // Above the capsule origin, game units.
		float capsule_radius{}, capsule_height{};
		float step_height{};
		bool grounded{};
	};
	struct result
	{
		vec origin{};
		vec consumed{}; // Displacement to remove from the shared tracking origin.
		bool moved{}, blocked{}, unsupported{}, restrained{};
	};
	inline vec horizontal(vec value) noexcept { return {value[0], value[1], 0}; }
	inline bool usable(const sweep_hit& hit) noexcept
	{
		return !hit.startsolid && !hit.allsolid && std::isfinite(hit.fraction) && hit.fraction >= 0 && hit.fraction <= 1;
	}

	// body(from,to) sweeps the native capsule; head(from,to) sweeps a head sphere.
	template <class Body, class Head> result resolve(const request& in, Body&& body, Head&& head)
	{
		using namespace hands;
		result out{.origin = in.origin};
		const auto residual = horizontal(in.residual);
		const float distance = length(residual);
		if (!free_climb::finite(in.origin) || !free_climb::finite(residual) || !std::isfinite(in.units_per_meter) ||
			in.units_per_meter <= 0 || !(in.capsule_radius > 0) || !(in.capsule_height > 0)) return out;

		const float dead_zone = dead_zone_meters * in.units_per_meter;
		if (distance > dead_zone)
		{
			const auto direction = scale(residual, 1 / distance);
			const auto wanted = scale(direction, std::min(distance - dead_zone, max_step_meters * in.units_per_meter));
			// Steep faces act as vertical walls: a physical step must not climb them.
			const auto slide = [&](vec from)
			{
				return free_climb::slide(from, wanted, skin, [&](vec a, vec b)
				{
					auto hit = body(a, b);
					if (hit.fraction < 1 && hit.normal[2] < walkable_normal)
					{
						const auto wall = horizontal(hit.normal);
						const float size = length(wall);
						hit.normal = size > .1f ? scale(wall, 1 / size) : vec{};
					}
					return hit;
				});
			};
			// Requires walkable ground below, so leaning over a ledge cannot fall.
			const auto settle = [&](vec& position, float drop)
			{
				const auto hit = body(position, sub(position, {0, 0, drop}));
				if (!usable(hit) || hit.fraction >= 1 || hit.normal[2] < walkable_normal) return false;
				const float fall = hit.fraction * drop;
				// Retain the native 1/8 unit ground clearance on level floors.
				if (fall > .13f) position[2] -= fall - .02f;
				return true;
			};
			const auto progress = [&](vec position) { return dot(sub(position, in.origin), direction); };

			const auto direct = slide(in.origin);
			out.blocked = direct.blocked;
			auto best = direct.position;
			bool supported = !in.grounded;
			if (in.grounded)
			{
				supported = settle(best, in.step_height + std::max(0.f, best[2] - in.origin[2]));
				if (direct.blocked && in.step_height > 0)
				{
					const auto up = body(in.origin, add(in.origin, {0, 0, in.step_height}));
					const float rise = usable(up) ? up.fraction * in.step_height - skin : 0;
					if (rise > .5f)
					{
						auto stepped = slide(add(in.origin, {0, 0, rise})).position;
						if (settle(stepped, rise + in.step_height + std::max(0.f, stepped[2] - in.origin[2] - rise)) &&
							(!supported || progress(stepped) > progress(best) + .01f))
						{
							best = stepped;
							supported = true;
						}
					}
				}
			}
			out.unsupported = !supported;
			const auto moved = horizontal(sub(best, in.origin));
			if (supported && length(moved) > .0001f)
			{
				out.origin = best;
				out.consumed = moved;
				out.moved = true;
			}
		}

		// Whatever the capsule could not follow remains as lean. Keep the head out
		// of walls by shifting the tracking origin, never by moving the capsule.
		const auto lean = sub(residual, out.consumed);
		const float reach = length(lean);
		const float radius = std::min(head_radius_meters * in.units_per_meter, in.capsule_radius * .5f);
		const float clear = in.capsule_radius - radius; // Already covered by the capsule.
		float allowed = std::min(reach, std::max(clear, max_lean_meters * in.units_per_meter));
		if (reach > clear)
		{
			auto from = out.origin;
			from[2] += std::clamp(std::isfinite(in.head_height) ? in.head_height : in.capsule_height,
				radius + skin, std::max(radius + skin, in.capsule_height - radius));
			const auto hit = head(from, add(from, lean));
			if (usable(hit)) allowed = std::min(allowed, std::max(clear, hit.fraction * reach));
		}
		if (allowed < reach)
		{
			out.consumed = add(out.consumed, scale(lean, 1 - allowed / reach));
			out.restrained = true;
		}
		return out;
	}
}
