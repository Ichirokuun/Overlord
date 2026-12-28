#pragma once
#include <array>
#include <string>

namespace vr::gameplay::lamp_shadow
{
	// Scene object number for hands which would otherwise use the native "none"
	// number (3999): lamps always skip that one. 4000..4011 are already used.
	inline constexpr unsigned hands_object = 4012;

	// Let nearby lamps include this scene object in their shadow maps. Call with
	// every submission; the link ends shortly after the calls stop.
	void link(unsigned object, const std::array<float, 3>& center, float radius) noexcept;
	std::string status();
	// Native instructions using the lamp table, for vr_body_status reports.
	std::string native_references();
}
