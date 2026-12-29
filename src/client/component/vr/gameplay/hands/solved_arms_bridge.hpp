#pragma once
#include "../../spatial_math.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>

// The upper arms the player sees, for a body which has to meet them. They are kept
// relative to the tracking origin: the body may be placed a frame later, after
// locomotion or a turn has moved that origin.
namespace vr::gameplay::hands::solved_arms_bridge
{
	using namespace spatial_math;
	using clock = std::chrono::steady_clock;
	struct arm { bool valid{}; vec shoulder{}, elbow{}; };

	namespace detail
	{
		struct entry { arm value{}; std::uint64_t generation{}; clock::time_point at{}; };
		struct storage { std::mutex mutex; std::array<entry, 2> hands{}; };
		inline storage& state() noexcept { static storage instance; return instance; }
		inline bool finite(vec v) noexcept { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
	}

	// World points. A gun showing one hand leaves the other hand's arm alone.
	inline void publish(std::uint64_t generation, anchor origin, unsigned hand, vec shoulder, vec elbow, clock::time_point now) noexcept
	{
		if (hand > 1 || !detail::finite(shoulder) || !detail::finite(elbow) || !detail::finite(origin.position)) return;
		const auto local = inverse(origin);
		const std::lock_guard lock(detail::state().mutex);
		detail::state().hands[hand] = {{true, transform_point(local, shoulder), transform_point(local, elbow)}, generation, now};
	}
	inline std::array<arm, 2> latest(std::uint64_t generation, anchor origin, clock::time_point now) noexcept
	{
		std::array<arm, 2> out{};
		const std::lock_guard lock(detail::state().mutex);
		for (unsigned hand = 0; hand < 2; ++hand)
		{
			const auto& e = detail::state().hands[hand];
			if (!e.value.valid || e.generation != generation || now < e.at || now - e.at > std::chrono::milliseconds(150)) continue;
			out[hand] = {true, transform_point(origin, e.value.shoulder), transform_point(origin, e.value.elbow)};
		}
		return out;
	}
}
