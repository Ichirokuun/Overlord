#pragma once
#include <string>

namespace vr::gameplay::player_body
{
	std::string status();
}

namespace vr::gameplay::first_person_shadow
{
	bool active() noexcept; // Hands and held weapons currently cast shadows.
	std::string status();
}
