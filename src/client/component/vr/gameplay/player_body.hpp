#pragma once
#include <string>

namespace vr::gameplay::player_body
{
	std::string status();
}

namespace vr::gameplay::first_person_shadow
{
	int hand_route() noexcept; // 0 while hands and held weapons cast no shadow.
	std::string status();
}
