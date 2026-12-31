#pragma once
#include <array>
#include <string>

// The head and hair of the visible body: drawn into shadow maps, never into the eyes.
namespace vr::gameplay::player_head
{
	// Asset owner (main scheduler). Chooses a model for these hands, or keeps it.
	void refresh(const std::string& hands);
	void retire(bool drained);
	// Scene submission, together with the visible body.
	void submit(const std::array<float, 3>& eye, const std::array<float, 3>& forward, const std::array<float, 3>& up,
		float body_yaw, const std::array<float, 4>& chest_turn);
	std::string status();
	std::string skeletons(); // Of better matches which could not be used.
}
