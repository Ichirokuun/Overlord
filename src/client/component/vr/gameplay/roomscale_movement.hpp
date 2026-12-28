#pragma once

namespace game
{
	struct pmove_t;
}

namespace vr::gameplay::roomscale_movement
{
	// Called after the outermost native walk/air move, before the ground trace
	// which PMove runs on its result. Shared by prediction and the server.
	void apply(game::pmove_t* pm, bool grounded) noexcept;
	// Whether the last predicted player move stayed on the ground.
	bool grounded() noexcept;
}
