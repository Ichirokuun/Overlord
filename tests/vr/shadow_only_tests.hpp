#pragma once
#include "component/scene_dobj_visibility.hpp"
#include "component/vr/gameplay/player_body_policy.hpp"
#include <memory>

namespace shadow_only_tests
{
	template <class Check>
	void run(Check&& check)
	{
		using namespace scene_models::dobj_visibility;
		constexpr std::uintptr_t image = 0x140000000, begin = 0x140C00000, end = 0x160000000, at = 0x140723380, records = 0x151000040;
		std::vector<std::uint8_t> code(16, 0x90);
		const auto put = [&](std::initializer_list<std::uint8_t> bytes, std::int64_t displacement)
		{
			code.insert(code.end(), bytes);
			const auto value = static_cast<std::int32_t>(displacement);
			const auto* raw = reinterpret_cast<const std::uint8_t*>(&value);
			code.insert(code.end(), raw, raw + 4);
		};
		const auto relative = [&](std::uintptr_t target, std::size_t opcode) { return std::int64_t(target) - std::int64_t(at + code.size() + opcode + 4); };
		put({0x4c, 0x8d, 0x35}, relative(records + 0x48, 3)); // lea r14,[rip+records.state]
		put({0x41, 0x80, 0xbc, 0x07}, records + records_size - image); // cmp byte [r15+rax+visibility],0
		code.push_back(0);
		put({0xe8}, 0x1234); // A call is no data reference.
		const auto found = referenced_data(code, at, image, begin, end);
		check(std::find(found.begin(), found.end(), records + 0x48) != found.end() &&
			std::find(found.begin(), found.end(), records + records_size) != found.end(), "table addresses are read from both addressing forms");
		check(table_candidates(found, {}) == std::vector<std::uintptr_t>{records}, "records and visibility bytes identify the table");
		const std::vector<std::uintptr_t> apart{records + records_size}, inserted{records + 0x90}, unrelated{records + stride};
		check(table_candidates(apart, inserted).size() == 1 && table_candidates(apart, {}).empty() && table_candidates(apart, unrelated).empty() &&
			referenced_data({}, at, image, begin, end).empty(), "one address alone is not a table");

		auto table = std::make_unique<std::array<std::byte, table_size>>();
		int body{}, head{}, soldier{};
		const auto place = [&](std::size_t i, const void* object, unsigned visible)
		{
			std::memcpy(table->data() + i * stride + object_offset, &object, sizeof(object));
			(*table)[records_size + i] = std::byte(visible);
		};
		const auto owned = [&](const void* o) { return o == &body; };
		place(3, &soldier, 1);
		check(inspect(*table, owned) == evidence::none, "a table without our body is not accepted");
		place(7, &body, 0);
		check(inspect(*table, owned) == evidence::listed, "an unseen body does not confirm the visibility bytes");
		place(7, &body, 1);
		place(8, &head, 1);
		check(inspect(*table, owned) == evidence::visible, "a visible body confirms the table");
		(*table)[records_size + 100] = std::byte{0x90};
		check(inspect(*table, owned) == evidence::none, "other data is not mistaken for visibility bytes");
		(*table)[records_size + 100] = std::byte{};
		hide(table->data(), [&](const void* o) { return o == &head; });
		check((*table)[records_size + 8] == std::byte{0} && (*table)[records_size + 7] == std::byte{1} && (*table)[records_size + 3] == std::byte{1},
			"only the head leaves the eyes");

		using vr::gameplay::player_body::native_head_score;
		check(native_head_score("viewhands_us_army", "head_us_army_a") > native_head_score("viewhands_us_army", "head_tf141_desert_a") &&
			native_head_score("viewhands_us_army", "head_tf141_desert_a") > 0 && !native_head_score("viewhands_us_army", "head_opfor_arab_a") &&
			!native_head_score("viewhands_us_army", "h2_gfl_m4a1_head"), "soldiers get a friendly soldier's head");
	}
}
