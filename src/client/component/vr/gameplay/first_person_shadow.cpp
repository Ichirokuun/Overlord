#include <std_include.hpp>
#include "player_body.hpp"
#include "player_body_policy.hpp"
#include "../head_pose_bridge.hpp"
#include "../settings.hpp"
#include "component/console.hpp"
#include "component/scheduler.hpp"
#include "game/dvars.hpp"
#include "loader/component_loader.hpp"
#include <utils/hook.hpp>
#include <utils/native_memory.hpp>

// The game never lets first-person models cast shadows. In VR the hands and held
// weapons are ordinary world objects, so their missing shadow is visible.
namespace vr::gameplay::first_person_shadow
{
	namespace
	{
		using player_body::find_shadow_mask;
		using player_body::shadow_rejection_mask;
		// Shadow-view initializer, then DObj/rigid visibility and shadow admission.
		// The initializer stores the mask; the others are patched only if they
		// carry the same constant instead of reading it from the view.
		constexpr std::array<std::uintptr_t, 5> sites{0x140727CB2, 0x140723475, 0x1407237AC, 0x140785232, 0x140785290};
		constexpr std::size_t window = 12;

		game::dvar_t* enabled{};
		game::dvar_t* route{};
		std::atomic_bool alive{true}, casting{};
		std::array<std::atomic<std::uintptr_t>, sites.size()> operands{};

		void set_casting(const bool cast)
		{
			if (casting.load() == cast) return;
			for (const auto& operand : operands)
			{
				// Clear only bit 24. Explicit no-shadow objects keep bit 6. One
				// byte changes, so a concurrent reader sees a complete old or new mask.
				if (const auto address = operand.load())
					utils::hook::set<std::uint8_t>(reinterpret_cast<void*>(address + 3),
						cast ? std::uint8_t{0} : static_cast<std::uint8_t>(shadow_rejection_mask >> 24));
			}
			casting = cast;
		}

		void refresh()
		{
			if (!operands[0].load()) return;
			set_casting(alive.load() && enabled && enabled->current.enabled && head_pose_bridge::get_status().enabled);
		}
	}

	int hand_route() noexcept { return casting.load(std::memory_order_relaxed) && route ? route->current.integer : 0; }

	std::string status()
	{
		std::string out = std::format("first_person_shadow enabled={} casting={} hand_route={} mask_sites=", enabled && enabled->current.enabled, casting.load(), hand_route());
		for (const auto& operand : operands) out += operand.load() ? '1' : '0';
		return out + '\n';
	}

	class component final : public component_interface
	{
		void post_unpack() override
		{
			enabled = dvars::register_bool(settings::first_person_shadows.name, settings::first_person_shadows.default_value,
				game::DVAR_FLAG_SAVED, "Let the hands and held weapons cast shadows in VR");
			route = dvars::register_int("vr_handShadowRoute", 2, 0, 2, game::DVAR_FLAG_NONE,
				"Diagnostic: how hands and held weapons are drawn while they cast shadows. 2 normal, 1 world object (hides held equipment), 0 first person");
			for (std::size_t i = 0; i < sites.size(); ++i)
			{
				std::array<std::uint8_t, window> code{};
				if (!utils::native_memory::read_bytes(code.data(), reinterpret_cast<const void*>(sites[i]), code.size())) continue;
				if (const auto offset = find_shadow_mask(code)) operands[i] = sites[i] + *offset;
			}
			if (!operands[0].load())
			{
				console::warn("[VR body] Native shadow mask not recognized; hands keep casting no shadow\n");
				return;
			}
			scheduler::loop(refresh, scheduler::pipeline::main);
		}
		void pre_destroy() override { alive = false; }
	};
}
REGISTER_COMPONENT(vr::gameplay::first_person_shadow::component)
