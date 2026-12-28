#include <std_include.hpp>
#include "lamp_shadow.hpp"
#include "lamp_shadow_table.hpp"
#include "component/fastfiles.hpp"
#include "component/scene_skeletal_model.hpp"
#include "component/scheduler.hpp"
#include "game/game.hpp"
#include "loader/component_loader.hpp"
#include <utils/native_memory.hpp>
#include <mutex>

// Sun shadows accept any scene object. Lamp shadows accept only objects linked to
// that lamp, which the game does for its own entities and never for ours.
namespace vr::gameplay::lamp_shadow
{
	namespace
	{
		static_assert(hands_object == scene_models::skeletal_model::scene_begin + scene_models::skeletal_model::capacity &&
			hands_object + 1 < scene_objects);
		static_assert(offsetof(game::GfxWorld, primaryLightEntityShadowVis) == 0x720);
		static_assert(offsetof(game::ComPrimaryLight, radius) == 92);
		using namespace std::chrono_literals;
		using clock = std::chrono::steady_clock;

		struct entry { unsigned object{}; clock::time_point at{}; };
		std::mutex mutex;
		std::array<entry, 8> entries{};
		std::atomic_bool alive{true};
		unsigned last_lamps{}, last_reached{};

		struct table_view
		{
			std::span<std::uint32_t> words;
			const game::ComPrimaryLight* lamps{};
			unsigned count{};
		};
		bool open(table_view& out) noexcept
		{
			if (!game::CL_IsCgameInitialized()) return false;
			const game::GfxWorld* world = *game::gfx_map;
			const game::ComWorld* lights = game::comWorld;
			if (!world || !lights || !lights->isInUse || !lights->primaryLights) return false;
			// Lamps follow the sun in both worlds' shared numbering.
			const auto first = world->lastSunPrimaryLightIndex + 1, end = world->primaryLightCount;
			if (!world->primaryLightEntityShadowVis || end <= first || end - first > maximum_lamps || lights->primaryLightCount < end) return false;
			out.count = end - first;
			out.lamps = lights->primaryLights + first;
			out.words = {world->primaryLightEntityShadowVis, table_words(out.count)};
			return true;
		}
		void unlink(unsigned object) noexcept
		{
			table_view table;
			if (!open(table)) return;
			for (unsigned i = 0; i < table.count; ++i) set(table.words, object, i, table.count, false);
		}
		void expire()
		{
			const auto now = clock::now();
			const std::lock_guard lock(mutex);
			for (auto& e : entries)
				if (e.object && now - e.at > 250ms) { unlink(e.object); e = {}; }
		}
	}

	void link(unsigned object, const std::array<float, 3>& center, float radius) noexcept
	{
		if (!alive.load(std::memory_order_relaxed) || !object || object >= scene_objects) return;
		const std::lock_guard lock(mutex);
		auto slot = std::find_if(entries.begin(), entries.end(), [&](const entry& e) { return e.object == object; });
		if (slot == entries.end()) slot = std::find_if(entries.begin(), entries.end(), [](const entry& e) { return !e.object; });
		table_view table;
		if (slot == entries.end() || !open(table)) return;
		*slot = {object, clock::now()};
		unsigned reached{};
		for (unsigned i = 0; i < table.count; ++i)
		{
			const auto& l = table.lamps[i];
			const bool on = reaches({{l.origin[0], l.origin[1], l.origin[2]}, l.radius}, center, radius);
			reached += on;
			set(table.words, object, i, table.count, on);
		}
		last_lamps = table.count;
		last_reached = reached;
	}

	std::string status()
	{
		const auto value = [](const char* name) -> std::string
		{
			const auto* dvar = game::Dvar_FindVar(name);
			return dvar ? std::to_string(int(dvar->current.enabled)) : "?";
		};
		const std::lock_guard lock(mutex);
		auto out = std::format("lamp_shadow lamps={} reached={} spot={} entity={} vfx_spot={} linked=", last_lamps, last_reached,
			value("r_spotLightShadows"), value("r_spotLightEntityShadows"), value("r_dynamicSpotLightShadows"));
		for (const auto& e : entries) if (e.object) out += std::format("{},", e.object);
		table_view table;
		if (open(table))
		{
			// The game's own entries check the assumed order: real objects have
			// low numbers, so the upper half must be nearly empty.
			unsigned low{}, high{};
			for (unsigned object = 0; object < 3998; ++object)
			{
				bool any{};
				for (unsigned i = 0; i < table.count && !any; ++i)
				{
					const auto bit = bit_index(object, i, table.count);
					any = (table.words[bit / 32] >> (bit % 32)) & 1;
				}
				if (any) ++(object < 2048 ? low : high);
			}
			out += std::format(" native_low={} native_high={}", low, high);
		}
		return out + '\n';
	}

	std::string native_code()
	{
		// Object visibility, shadow views, scene insertion and lamp shadow lists.
		constexpr std::array<std::pair<std::uintptr_t, std::uintptr_t>, 4> regions{{
			{0x140722F00, 0x140724C00}, {0x140727800, 0x140728400}, {0x140775C40, 0x140777300}, {0x140784C00, 0x140786400}}};
		std::string out;
		for (const auto& [begin, end] : regions)
			for (auto at = begin; at < end; at += 64)
			{
				std::array<std::uint8_t, 64> code{};
				if (!utils::native_memory::read_bytes(code.data(), reinterpret_cast<const void*>(at), code.size())) continue;
				out += std::format("code {:x} ", at);
				for (const auto byte : code) out += std::format("{:02x}", byte);
				out += '\n';
			}
		return out;
	}

	class component final : public component_interface
	{
		void post_unpack() override
		{
			fastfiles::on_pre_unload([]
			{
				// The table goes away with its level.
				const std::lock_guard lock(mutex);
				entries = {};
			});
			scheduler::loop(expire, scheduler::pipeline::main, 250ms);
		}
		void pre_destroy() override { alive = false; }
	};
}
REGISTER_COMPONENT(vr::gameplay::lamp_shadow::component)
