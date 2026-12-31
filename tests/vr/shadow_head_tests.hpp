#pragma once
#include "component/vr/gameplay/shadow_head.hpp"
#include <vector>

namespace shadow_head_tests
{
	template <class Check>
	void run(Check&& check)
	{
		using namespace vr::gameplay::shadow_head;
		using namespace vr::gameplay::shadow_head::detail;
		const auto near = [](const vec& a, const vec& b, float most = .01f) { const auto d = sub(a, b); return dot(d, d) < most * most; };
		const auto same = [](const quat& a, const quat& b)
		{ float d{}; for (int i = 0; i < 4; ++i) d += a[i] * b[i]; return std::abs(d) > .99995f; };

		// Choice.
		check(mod_head_score("h2_gfl_m4a1_viewhands", "h2_gfl_m4a1_head", true) == own_head &&
			mod_head_score("h2_gfl_m4a1_viewhands_player", "h2_gfl_m4a1_head", false) == own_head, "mod hands select their own head");
		check(mod_head_score("h1_gfl_ump40_viewhands", "h2_gfl_m4a1_head", true) > mod_head_score("h1_gfl_ump40_viewhands", "h2_gfl_suomi_head", true) &&
			mod_head_score("h1_gfl_ump40_viewhands", "h2_gfl_suomi_head", true) > mod_head_score("h1_gfl_ump40_viewhands", "s1_gfl_mp7_head", false) &&
			mod_head_score("h1_gfl_ump40_viewhands", "s1_gfl_mp7_head", false) > 0, "a character without a head borrows one from the same mod, with hair first");
		check(!mod_head_score("h1_gfl_ump40_viewhands", "head_sp_sas_woodland_price", false) && !mod_head_score("h1_gfl_ump40_viewhands", "h2_gfl_ro635_head_dmg", false) &&
			!mod_head_score("h1_gfl_ump40_viewhands", "h2_gfl_commander_head_nofacial", true) && !mod_head_score("h1_gfl_ump40_viewhands", "h2_gfl_m4a1_hair", true) &&
			!mod_head_score("viewhands_player_usmc", "h2_gfl_m4a1_head", true) && !mod_head_score("hero_viewhands", "hero_two_head", true) &&
			!mod_head_score("other_girl_viewhands", "h2_gfl_m4a1_head", true), "soldiers, damaged heads, hair and other mods are never borrowed");
		check(hair_name("h2_gfl_m4a1_head") == "h2_gfl_m4a1_hair" && hair_name("head_sp_price").empty(), "hair is named after its head");

		// The same head authored upright in model space and in a chest bone's own space.
		const auto rest = normalize({-.5f, -.5f, -.5f, .5f}); // +x up, +y forward, +z left.
		check(near(rotate(rest, {1, 0, 0}), {0, 0, 1}) && near(rotate(rest, {0, 1, 0}), {1, 0, 0}) && near(rotate(rest, {0, 0, 1}), {0, 1, 0}), "bone convention");
		const std::vector<bone_source> upright_head{
			{"tag_origin", -1, {{0, 0, 0, 1}, {0, 0, 0}}}, {"j_spine4", 0, {rest, {-1, 0, 50}}}, {"j_neck", 1, {rest, {0, 0, 58}}},
			{"j_head", 2, {rest, {1, 0, 62}}}, {"j_eyeball_le", 3, {rest, {4, 1.2f, 64}}}, {"j_eyeball_ri", 3, {rest, {4, -1.2f, 64}}},
			{"j_collar", 1, {rest, {2, 0, 55}}}};
		std::vector<bone_source> local_head;
		for (const auto& b : upright_head)
			local_head.push_back({b.name, b.parent, {normalize(multiply(conjugate(rest), b.bind.rotation)), rotate(conjugate(rest), sub(b.bind.position, {-1, 0, 50}))}});
		const auto a = bind(upright_head), b = bind(local_head);
		check(a.valid() && b.valid() && a.bone == std::array<int, 3>{1, 2, 3}, "a head can start at any bone");
		check(near(rotate(a.upright, {1, 0, 0}), {1, 0, 0}) && near(rotate(a.upright, {0, 0, 1}), {0, 0, 1}), "an upright head faces forward");
		check(near(rotate(b.upright, {0, 1, 0}), {1, 0, 0}) && near(rotate(b.upright, {1, 0, 0}), {0, 0, 1}), "a head in bone space is stood up");

		const float yaw = 1.1f;
		const quat turn = axis_angle({0, 0, 1}, yaw);
		const vec eye{100, 200, 60};
		std::array<joint, 16> first{}, second{};
		for (const float pitch : {0.f, .5f, -.4f})
		{
			const auto view = multiply(turn, axis_angle({0, 1, 0}, pitch));
			const auto turns = follow(yaw, turn, rotate(view, {1, 0, 0}), rotate(view, {0, 0, 1}));
			check(same(turns.of[head], view) && same(turns.of[chest], turn), "the head turns with the headset and the chest does not");
			const auto to = solve(a, turns, a.upright, head, eye, 1);
			check(pose(a, to, 1, first) && pose(b, solve(b, turns, b.upright, head, eye, 1), 1, second), "both heads can be posed");
			check(near(first[3].position, eye) && near(first[4].position, add(eye, rotate(view, {3, 1.2f, 2}))), "eyes stay with the turned skull");
			for (unsigned i = 0; i < a.count; ++i)
				check(near(first[i].position, second[i].position), "bind space does not change the pose");
			check(near(sub(first[6].position, first[1].position), rotate(turn, {3, 0, 5})), "the collar stays with the chest");
		}
		// Far beyond the neck's range.
		const auto limited = follow(yaw, turn, rotate(turn, {-1, 0, 0}), {0, 0, 1});
		const auto facing = rotate(limited.of[head], {1, 0, 0});
		check(dot(facing, rotate(turn, {1, 0, 0})) > .3f, "the head never faces backwards");

		// Attached to a body's own chest bone, in the body's bind space.
		const joint body_chest{rest, {-1, 0, 48}};
		const auto base = normalize(multiply(body_chest.rotation, conjugate(b.bind[b.bone[chest]].rotation)));
		turns still;
		check(pose(b, solve(b, still, base, chest, body_chest.position, 1), 1, first) && near(first[3].position, {1, 0, 60}) && same(first[3].rotation, rest),
			"at rest a head sits on the body's chest exactly as attached models do");

		// Hair: its own skeleton, following the shared bone.
		const std::vector<bone_source> hair_bones{{"j_head", -1, {}}, {"hair_tip", 0, {{0, 0, 0, 1}, {-10, -2, 0}}}};
		const auto hair = bind(hair_bones);
		check(hair.valid() && attaches(hair, a), "hair starting at the head bone attaches");
		const auto view = multiply(turn, axis_angle({0, 1, 0}, .5f));
		const auto to = solve(a, follow(yaw, turn, rotate(view, {1, 0, 0}), rotate(view, {0, 0, 1})), a.upright, head, eye, 1.1f);
		check(pose(hair, to, 1.1f, first) && near(first[0].position, eye) && near(first[1].position, add(eye, rotate(view, {-2.2f, 0, -11}))),
			"hair hangs behind the turned head");
		const std::vector<bone_source> roots{{"j_neck", -1, {rest, {0, 0, 58}}}, {"j_head", -1, {rest, {1, 0, 62}}}, {"hair_tip", 1, {rest, {-1, 0, 52}}}};
		const auto separate = bind(roots);
		check(separate.valid() && separate.group[2] == head && pose(separate, to, 1.1f, first) && near(first[1].position, eye), "separate root bones are supported");
		// Head without a neck bone: neck geometry follows the closest shared bone.
		auto no_neck = to;
		no_neck.valid[neck] = false;
		check(pose(separate, no_neck, 1.1f, first) && near(sub(first[0].position, eye), scale(rotate(view, {-1, 0, -4}), 1.1f)), "a missing neck falls back to the nearest shared bone");

		const std::vector<bone_source> prop{{"tag_origin", -1, {}}, {"j_gun", 0, {}}};
		check(!bind(prop).valid() && !attaches(bind(prop), a) && !pose(bind(prop), to, 1, first), "a model without these bones is rejected");
		std::vector<bone_source> broken = upright_head;
		broken[3].bind.position[0] = std::numeric_limits<float>::quiet_NaN();
		check(!bind(broken).valid(), "an invalid bind pose is rejected");
	}
}
