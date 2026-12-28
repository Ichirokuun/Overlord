#pragma once
#include <array>
#include <string>

namespace vr::gameplay::lamp_shadow
{
	// Scene objects 4012 and 4013: left (or both empty) and right hand. Lamps always
	// skip the native first-person number 3999. 4000..4011 are already used.
	inline constexpr unsigned hands_object = 4012;

	// Let nearby lamps include this scene object in their shadow maps. Call with
	// every submission; the link ends shortly after the calls stop.
	void link(unsigned object, const std::array<float, 3>& center, float radius) noexcept;
	std::string status();
	// Native scene and shadow code, for vr_body_status reports.
	std::string native_code();
}
