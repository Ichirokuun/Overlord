#pragma once
#include "component/vr/gameplay/hands/solved_arms_bridge.hpp"
#include "component/vr/gameplay/lamp_shadow_table.hpp"
#include "component/vr/gameplay/player_body_pose.hpp"
#include "component/vr/gameplay/player_body_policy.hpp"
#include <limits>
#include <vector>

namespace player_body_tests
{
	using namespace vr::gameplay::player_body;

	// Proportions of a 70-unit character in an A-pose, with arbitrary bone axes.
	inline std::vector<bone_definition> skeleton(float heading = 0, float size = 1)
	{
		struct joint { const char* name; int parent; vec at; };
		const std::array<joint, 26> joints{{
			{"tag_origin", -1, {0, 0, 0}}, {"j_mainroot", 0, {0, 0, 38}},
			{"j_hip_le", 1, {0, 4, 37}}, {"j_hip_ri", 1, {0, -4, 37}},
			{"j_spinelower", 1, {0, 0, 41}}, {"j_knee_le", 2, {.6f, 4.3f, 20}}, {"j_knee_ri", 3, {.6f, -4.3f, 20}},
			{"j_spineupper", 4, {0, 0, 46}}, {"j_ankle_le", 5, {-.6f, 4.6f, 4}}, {"j_ankle_ri", 6, {-.6f, -4.6f, 4}},
			{"j_spine4", 7, {-.5f, 0, 51}}, {"j_ball_le", 8, {5, 4.8f, 1.2f}}, {"j_ball_ri", 9, {5, -4.8f, 1.2f}},
			{"j_clavicle_le", 10, {0, 1, 56}}, {"j_clavicle_ri", 10, {0, -1, 56}}, {"j_neck", 10, {0, 0, 59}},
			{"j_shoulder_le", 13, {0, 7, 56}}, {"j_shoulder_ri", 14, {0, -7, 56}}, {"j_head", 15, {0, 0, 62}},
			{"j_elbow_le", 16, {-.5f, 14, 47.5f}}, {"j_elbow_ri", 17, {-.5f, -14, 47.5f}},
			{"j_wrist_le", 19, {.5f, 20, 39.5f}}, {"j_wrist_ri", 20, {.5f, -20, 39.5f}},
			{"j_knee_bulge_le", 5, {1.5f, 4.3f, 20}}, {"j_index_le", 21, {1, 22.5f, 36}}, {"j_index_ri", 22, {1, -22.5f, 36}}}};
		std::vector<bone_definition> out;
		const anchor placed{{120, -40, 7}, yaw_rotation(heading)}; // Neither centered nor on z=0.
		for (std::size_t i = 0; i < joints.size(); ++i)
			out.push_back({joints[i].name, joints[i].parent, compose(placed,
				{scale(joints[i].at, size), normalize({.1f * float(i % 5), .3f, -.2f * float(i % 3), 1})})});
		return out;
	}

	// The same character with the topology of the native first-person bodies: the
	// arms hang from the camera, outside the pelvis, and come before the spine.
	inline std::vector<bone_definition> first_person_skeleton(float heading = 0)
	{
		const auto source = skeleton(heading);
		const auto view = [&](const char* name, int parent) { return bone_definition{name, parent, source[10].bind}; };
		std::vector<bone_definition> out{source[0], source[1], view("tag_view", 0), view("tag_ads", 2), view("tag_torso", 3), view("tag_sync", 0)};
		std::vector<int> moved(source.size(), -1);
		moved[0] = 0; moved[1] = 1;
		for (const bool arms : {true, false}) for (std::size_t i = 2; i < source.size(); ++i)
		{
			const auto has = [&](std::string_view text) { return source[i].name.find(text) != std::string_view::npos; };
			if ((has("clavicle") || has("shoulder") || has("elbow") || has("wrist") || has("index")) != arms) continue;
			moved[i] = static_cast<int>(out.size());
			out.push_back(source[i]);
			out.back().parent = has("clavicle") ? 4 : moved[static_cast<std::size_t>(source[i].parent)];
		}
		return out;
	}

	template <class Check> void run(const Check& check)
	{
		const auto close_to = [](float a, float b, float tolerance = .02f) { return std::abs(a - b) <= tolerance; };
		const auto apart = [](vec a, vec b) { return length(sub(a, b)); };
		const auto bones = skeleton();
		const auto r = bind_rig(bones);
		check(r.valid() && close_to(r.shoulders[2], 56, .2f) && close_to(r.ankle_height, 4.1f, .2f) && r.spine_count == 3,
			"player body binds a standing skeleton");
		const auto turned = bind_rig(skeleton(1.9f));
		check(turned.valid() && apart(turned.bind[11].position, r.bind[11].position) < .02f && turned.bind[11].position[0] > 3,
			"player body normalizes the model's heading");
		{
			auto bad = bones; bad[5].name = "missing";
			auto lying = bones; for (auto& b : lying) b.bind = compose({{}, pitch_rotation(1.57f)}, b.bind);
			auto broken = bones; broken[8].parent = 9;
			auto infinite = bones; infinite[4].bind.position[1] = std::numeric_limits<float>::infinity();
			check(!bind_rig(bad).valid() && !bind_rig(lying).valid() && !bind_rig(broken).valid() &&
				!bind_rig(infinite).valid() && !bind_rig({}).valid(), "player body rejects unsuitable skeletons");
		}

		constexpr float units = 39.37f, frame = 1.f / 90;
		std::array<anchor, 255> pose{};
		{
			// Attaching the camera branch must give the squad model's exact pose.
			const auto ordinary = skeleton(.4f), split = first_person_skeleton(.4f);
			const auto a = bind_rig(ordinary), b = bind_rig(split);
			check(a.valid() && b.valid() && split.size() == ordinary.size() + 4, "a first-person body binds");
			for (const float height : {60.f, 40.f, 11.f})
			{
				animator first, second; input in; in.eye = {500, 900, 100 + height}; in.floor = 100; in.yaw = 2.1f; in.dt = frame; in.units_per_meter = units;
				std::array<anchor, 255> other{};
				bool same = true;
				for (int i = 0; i < 30; ++i) same &= first.update(a, in, pose) && second.update(b, in, other);
				for (std::size_t i = 0; i < split.size(); ++i)
				{
					for (std::size_t n = 0; n < ordinary.size(); ++n) if (ordinary[n].name == split[i].name)
						same &= apart(pose[n].position, other[i].position) < .02f &&
							std::abs(std::abs(pose[n].rotation[0] * other[i].rotation[0] + pose[n].rotation[1] * other[i].rotation[1] +
								pose[n].rotation[2] * other[i].rotation[2] + pose[n].rotation[3] * other[i].rotation[3]) - 1) < .001f;
					if (i == 2 || i == 4) same &= apart(other[i].position, pose[10].position) < .02f;
				}
				check(same, "a first-person body moves like a squad model");
			}
			auto odd = ordinary; odd[16].parent = 5;
			auto loose = ordinary; loose[2].parent = 0;
			check(!bind_rig(odd).valid() && !bind_rig(loose).valid(), "arms on a leg and legs without a pelvis are rejected");
		}
		const auto lengths_kept = [&]
		{
			for (const auto& leg : r.legs)
				if (!close_to(apart(pose[leg.root].position, pose[leg.middle].position), apart(r.bind[leg.root].position, r.bind[leg.middle].position)) ||
					!close_to(apart(pose[leg.middle].position, pose[leg.end].position), apart(r.bind[leg.middle].position, r.bind[leg.end].position)))
					return false;
			return true;
		};
		const auto settle = [&](float height, float yaw)
		{
			animator a;
			input in; in.eye = {500, 900, 100 + height}; in.floor = 100; in.yaw = yaw; in.dt = frame; in.units_per_meter = units;
			bool ok = true;
			for (int i = 0; i < 90; ++i) ok &= a.update(r, in, pose);
			return ok;
		};
		const auto middle = [&](int a, int b) { return mix(pose[a].position, pose[b].position, .5f); };

		for (const float yaw : {0.f, 2.4f, -1.1f})
		{
			const vec forward{std::cos(yaw), std::sin(yaw), 0}, left{-std::sin(yaw), std::cos(yaw), 0};
			check(settle(60, yaw) && lengths_kept(), "standing body keeps its bone lengths");
			const auto hips = middle(2, 3), feet = middle(8, 9);
			check(close_to(pose[8].position[2], 104.1f, .3f) && close_to(pose[9].position[2], 104.1f, .3f), "standing feet rest on the floor");
			check(dot(sub(hips, {500, 900, 0}), forward) < -3 && dot(sub(hips, {500, 900, 0}), forward) > -7 && hips[2] > 133,
				"standing torso hangs just behind the eyes");
			check(std::abs(dot(sub(feet, hips), forward)) < 3 && dot(sub(pose[8].position, pose[9].position), left) > 6,
				"standing feet stay under the hips");
			check(dot(sub(pose[11].position, pose[8].position), forward) > 4, "toes point where the body faces");
			for (const int bone : {19, 20, 21, 22, 24, 25, 18})
			{
				const auto from_chest = sub(pose[bone].position, mix(hips, pose[10].position, .5f));
				check(std::abs(dot(from_chest, forward)) < 5 && std::abs(dot(from_chest, left)) < 6, "body arms stay inside the torso");
			}
			check(apart(pose[23].position, pose[5].position) < 1, "helper bones follow their joint");
			check(dot(sub(pose[23].position, pose[5].position), forward) > .6f, "legs do not twist about their length");

			check(settle(40, yaw) && lengths_kept(), "crouched body keeps its bone lengths");
			const auto low = middle(2, 3);
			check(low[2] < 125 && low[2] > 106 && dot(sub(middle(5, 6), low), forward) > 5, "crouching bends the knees forward");
			check(close_to(pose[8].position[2], 104.1f, .4f), "crouched feet rest on the floor");

			check(settle(11, yaw) && lengths_kept(), "prone body keeps its bone lengths");
			const auto flat = middle(2, 3);
			check(flat[2] < 109 && dot(sub(middle(8, 9), {500, 900, 0}), forward) < -40, "prone legs trail behind the head");
			for (const int bone : {2, 3, 5, 6, 8, 9}) check(pose[bone].position[2] > 100.5f, "prone legs stay above the floor");
		}

		// Modded characters are often shorter or taller than the native soldiers.
		for (const float size : {.8f, .9f, 1.12f})
		{
			const auto other = bind_rig(skeleton(.7f, size));
			animator a; input in; in.eye = {0, 0, 60}; in.dt = frame; in.units_per_meter = units;
			bool ok = other.valid();
			for (int i = 0; i < 90; ++i) ok &= a.update(other, in, pose);
			check(ok && close_to(pose[8].position[2], other.ankle_height, .3f) && close_to(pose[9].position[2], other.ankle_height, .3f),
				"other body sizes stand on the floor");
			const float shoulders = middle(16, 17)[2];
			// A taller one has to bend its knees to fit under the same eyes.
			check(middle(2, 3)[2] > std::min(37 * size * .95f, 33.f) && shoulders < 55 && std::abs(shoulders - pose[10].position[2]) < 8,
				"other body sizes stay upright below the head");
		}

		// The body's sleeves meet the arms which the tracked hands draw.
		for (const float yaw : {0.f, 2.4f}) for (const float height : {60.f, 40.f, 11.f})
			for (const vec reach : {vec{0, 0, -11}, vec{9, 3, -6}, vec{3, 2, 10}, vec{0, 0, 11}, vec{-8, 5, -3}, vec{0, -10, 0}})
		{
			input in; in.eye = {500, 900, 100 + height}; in.floor = 100; in.yaw = yaw; in.dt = frame; in.units_per_meter = units;
			animator plain, joined;
			std::array<anchor, 255> before{};
			check(plain.update(r, in, before), "a body without drawn arms has a pose");
			for (unsigned side = 0; side < 2; ++side)
			{
				const vec out{reach[0], side ? -reach[1] : reach[1], reach[2]};
				const auto shoulder = add(in.eye, rotate(yaw_rotation(yaw), {-3, side ? -7.f : 7.f, -8}));
				in.arms[side] = {true, shoulder, add(shoulder, rotate(yaw_rotation(yaw), out))};
			}
			check(joined.update(r, in, pose) && lengths_kept(), "a body with drawn arms has a pose");
			bool met = true, hidden = true, rest = true;
			for (unsigned side = 0; side < 2; ++side)
			{
				const auto& arm = r.arms[side];
				const auto& drawn = in.arms[side];
				met &= apart(pose[arm.root].position, drawn.shoulder) < .05f && apart(pose[arm.middle].position, drawn.elbow) < .05f;
				const auto way = [&](int bone, int next) { return unit(rotate(multiply(pose[bone].rotation, conjugate(r.bind[bone].rotation)), sub(r.bind[next].position, r.bind[bone].position))); };
				const auto upper = unit(sub(drawn.elbow, drawn.shoulder));
				met &= dot(way(arm.root, arm.middle), upper) > .999f;
				hidden &= dot(way(arm.middle, arm.end), upper) < -.999f;
				hidden &= apart(pose[arm.end].position, before[arm.end].position) < .01f && apart(pose[side ? 25 : 24].position, before[side ? 25 : 24].position) < .01f;
			}
			for (int i = 0; i < r.count; ++i)
				if (!r.below(i, r.arms[0].root) && !r.below(i, r.arms[1].root)) rest &= apart(pose[i].position, before[i].position) < .001f;
			check(met, "the body's upper arms lie along the drawn arms");
			check(hidden, "the body's forearms and hands stay hidden");
			check(rest, "drawn arms do not move the rest of the body");

			// A sleeve which could not be trimmed moves back along itself.
			auto drawn_back = in;
			drawn_back.pull = {5, 5};
			animator pulled;
			const auto joined_pose = pose;
			check(pulled.update(r, drawn_back, pose), "a sleeve drawn back has a pose");
			bool back = true;
			for (unsigned side = 0; side < 2; ++side)
			{
				const auto away = scale(unit(sub(in.arms[side].elbow, in.arms[side].shoulder)), -5);
				for (const int bone : {r.arms[side].root, r.arms[side].middle})
					back &= apart(pose[bone].position, add(joined_pose[bone].position, away)) < .01f;
				back &= apart(pose[r.arms[side].end].position, joined_pose[r.arms[side].end].position) < .01f;
			}
			check(back, "only the sleeve moves back, not the arm's direction or the hidden hand");

			// One arm drawn, one far away or unusable.
			const auto far_away = add(in.arms[0].shoulder, {0, 0, 40});
			in.arms[0] = {true, far_away, add(far_away, {0, 0, 11})};
			in.arms[1].elbow = in.arms[1].shoulder;
			animator odd;
			check(odd.update(r, in, pose), "unusual drawn arms keep the pose");
			const auto torso = compose(pose[r.chest], compose(inverse(r.bind[r.chest]), {r.bind[r.arms[0].root].position})).position;
			check(apart(pose[r.arms[0].root].position, torso) < .26f * units &&
				apart(pose[r.arms[0].middle].position, pose[r.arms[0].root].position) < 17.5f, "a distant arm does not stretch the body");
			bool folded = true;
			for (const int bone : {17, 20, 22, 25}) folded &= apart(pose[bone].position, before[bone].position) < .001f;
			in.arms[1] = {true, {0, std::numeric_limits<float>::quiet_NaN(), 0}, {}};
			folded &= odd.update(r, in, pose) && apart(pose[17].position, before[17].position) < .5f;
			check(folded, "an unusable drawn arm is folded away");
		}
		{
			namespace bridge = vr::gameplay::hands::solved_arms_bridge;
			const auto start = bridge::clock::now();
			const anchor origin{{100, 50, 0}, yaw_rotation(.3f)}, moved{{140, 20, 8}, yaw_rotation(1.8f)};
			const vec shoulder{105, 52, 50}, elbow{109, 57, 41};
			bridge::publish(7, origin, 0, shoulder, elbow, start);
			auto arms = bridge::latest(7, origin, start);
			check(arms[0].valid && !arms[1].valid && apart(arms[0].shoulder, shoulder) < .01f && apart(arms[0].elbow, elbow) < .01f,
				"a drawn arm reaches the body");
			bridge::publish(7, origin, 1, elbow, shoulder, start + std::chrono::milliseconds(20));
			arms = bridge::latest(7, moved, start + std::chrono::milliseconds(20));
			const auto carried = compose(moved, inverse(origin));
			check(arms[0].valid && arms[1].valid && apart(arms[0].elbow, transform_point(carried, elbow)) < .01f &&
				apart(arms[1].elbow, transform_point(carried, shoulder)) < .01f, "drawn arms move with locomotion and turning");
			bridge::publish(7, origin, 0, {std::numeric_limits<float>::infinity(), 0, 0}, elbow, start + std::chrono::milliseconds(30));
			bridge::publish(7, origin, 2, shoulder, elbow, start);
			arms = bridge::latest(7, origin, start + std::chrono::milliseconds(160));
			check(!arms[0].valid && arms[1].valid && !bridge::latest(8, origin, start)[0].valid && !bridge::latest(7, origin, start - std::chrono::milliseconds(1))[0].valid,
				"old, recentred and invalid arms are not used");
		}

		// Physical ducking must not jump between postures.
		{
			animator a; input in; in.floor = 0; in.dt = frame; in.units_per_meter = units;
			float largest{}; vec last{}; bool ok = true;
			for (int i = 0; i <= 600; ++i)
			{
				in.eye = {0, 0, 66 - 58.f * float(i) / 600};
				ok &= a.update(r, in, pose) && lengths_kept();
				for (const int bone : {2, 3, 5, 6}) ok &= pose[bone].position[2] > 2;
				if (i) largest = std::max(largest, apart(pose[r.pelvis].position, last));
				last = pose[r.pelvis].position;
			}
			check(ok && largest < .5f, "posture changes continuously and stays above the floor");
		}

		// Feet are planted in the world while they carry weight.
		for (const float speed : {50.f, 110.f, 190.f, 285.f}) for (const float course : {0.f, 1.57f, 3.14f})
		{
			animator a; input in; in.floor = 0; in.dt = frame; in.units_per_meter = units;
			std::array<vec, 2> last{}; float slide{}, highest{}; int steps{}; std::array<bool, 2> raised{}; bool ok = true;
			for (int i = 0; i < 360; ++i)
			{
				const float t = float(i) * frame;
				in.eye = {speed * t * std::cos(course), speed * t * std::sin(course), 60};
				ok &= a.update(r, in, pose) && lengths_kept();
				for (unsigned s = 0; s < 2; ++s)
				{
					const auto foot = pose[r.legs[s].end].position;
					const bool up_now = foot[2] > r.ankle_height + .35f;
					if (i > 90 && !up_now && !raised[s]) slide = std::max(slide, std::hypot(foot[0] - last[s][0], foot[1] - last[s][1]));
					if (i > 90 && up_now && !raised[s]) ++steps;
					raised[s] = up_now; last[s] = foot; highest = std::max(highest, foot[2]);
				}
			}
			check(ok && highest < 24, "walking keeps a valid pose");
			check(steps >= 4 && steps <= 18, "walking takes a plausible number of steps");
			check(slide < speed * frame * .75f, "planted feet do not glide with the body");
		}
		{
			gait g; std::array<placed_foot, 2> feet = g.update({}, 0, true, 4.6f, frame);
			const auto before = feet;
			for (int i = 0; i < 30; ++i) feet = g.update({1.5f, 0, 0}, .3f, true, 4.6f, frame);
			check(apart(feet[0].position, before[0].position) < .01f && apart(feet[1].position, before[1].position) < .01f,
				"small sway does not move the feet");
			bool both{};
			for (int i = 0; i < 120; ++i)
			{
				feet = g.update({1.5f, 0, 0}, 1.2f, true, 4.6f, frame);
				both |= feet[0].lift > .2f && feet[1].lift > .2f;
			}
			check(!both && std::abs(feet[0].yaw - 1.2f) < .3f && std::abs(feet[1].yaw - 1.2f) < .3f, "turning in place steps one foot at a time");
			feet = g.update({900, 0, 40}, 0, true, 4.6f, frame);
			check(close_to(feet[0].position[0], 900) && close_to(feet[0].position[2], 40) && feet[0].lift == 0, "teleport starts a new stance");
			for (int i = 0; i < 40; ++i) feet = g.update({900 + 2.f * float(i), 0, 60}, 0, false, 4.6f, frame);
			check(close_to(feet[0].position[0], 978, 4.f) && feet[0].lift > 1, "airborne feet travel with the body");
		}
		{
			animator a; input in; in.eye = {0, 0, 60}; in.units_per_meter = units; in.dt = frame;
			in.eye[0] = std::numeric_limits<float>::quiet_NaN();
			check(!a.update(r, in, pose), "invalid tracking hides the body");
			in.eye[0] = 0;
			check(a.update(r, in, pose), "the body recovers after invalid tracking");
		}

		check(model_score("viewhands_arctic", "viewbody_arctic") > model_score("viewhands_arctic", "body_tf141_arctic_a") &&
			model_score("viewhands_us_army", "body_us_army_assault_a") > model_score("viewhands_us_army", "viewbody_tf141_forest") &&
			model_score("viewhands_us_army", "viewbody_tf141_forest") > model_score("viewhands_us_army", "body_tf141_assault_a"),
			"body selection prefers the player's outfit");
		for (const auto name : {"body_opforce_arctic_smg", "body_militia_ar", "viewbody_tf141_injured", "viewbody_tf141_wet", "head_tf141_a", "viewhands_tf141", ""})
			check(model_score("viewhands_tf141", name) == 0, "body selection rejects other models");

		// Names from a published character mod, next to native and squad models.
		{
			struct expected { std::string_view hands, body; };
			constexpr std::array loaded{
				std::string_view{"h2_gfl_ump45_viewbody"}, std::string_view{"h2_gfl_ump9_viewbody"}, std::string_view{"h2_gfl_ump9_viewhands"},
				std::string_view{"h2_gfl_st_ar15_viewbody"}, std::string_view{"h2_gfl_m4a1_viewbody"}, std::string_view{"h2_gfl_m4a1_body"},
				std::string_view{"h2_gfl_m4_sopmod_ii_body"}, std::string_view{"h2_gfl_m4_sopmod_ii_viewbody_uaz"},
				std::string_view{"h2_gfl_m4_sopmod_ii_viewbody"}, std::string_view{"h2_gfl_m4_sopmod_ii_head"},
				std::string_view{"viewbody_arctic"}, std::string_view{"viewbody_tf141_forest"}, std::string_view{"body_us_army_assault_a"}};
			for (const auto& [hands, body] : {expected{"h2_gfl_ump45_viewhands", "h2_gfl_ump45_viewbody"},
				expected{"h2_gfl_ump9_viewhands", "h2_gfl_ump9_viewbody"}, expected{"h2_gfl_ump9_viewhands_player", "h2_gfl_ump9_viewbody"},
				expected{"h2_gfl_st_ar15_viewhands", "h2_gfl_st_ar15_viewbody"}, expected{"h2_gfl_m4a1_viewhands", "h2_gfl_m4a1_viewbody"},
				expected{"h2_gfl_m4_sopmod_ii_viewhands", "h2_gfl_m4_sopmod_ii_viewbody"}, expected{"viewhands_arctic", "viewbody_arctic"},
				expected{"viewhands_us_army", "body_us_army_assault_a"}, expected{"viewhands_player_us_army", "body_us_army_assault_a"}})
			{
				const auto best = std::max_element(loaded.begin(), loaded.end(), [&](std::string_view a, std::string_view b)
					{ return model_score(hands, a) < model_score(hands, b); });
				check(*best == body, "body selection follows the outfit a mod or level gave the player");
			}
		}
		check(model_score("h2_gfl_m4_sopmod_ii_viewhands", "h2_gfl_m4_sopmod_ii_viewbody") > model_score("h2_gfl_m4_sopmod_ii_viewhands", "h2_gfl_m4_sopmod_ii_body") &&
			model_score("h2_gfl_m4_sopmod_ii_viewhands", "h2_gfl_m4_sopmod_ii_body") > model_score("h2_gfl_m4_sopmod_ii_viewhands", "h2_gfl_m4_sopmod_ii_viewbody_uaz") &&
			model_score("h2_gfl_m4_sopmod_ii_viewhands", "h2_gfl_m4_sopmod_ii_viewbody_uaz") > model_score("h2_gfl_m4_sopmod_ii_viewhands", "viewbody_tf141_forest"),
			"a mod's exact body comes before its variants and native models");
		check(model_score("shadow_viewhands", "shadow_viewbody") > 0 && model_score("pack_viewhands_ghost", "pack_body_ghost_snow") > 0,
			"mod bodies may use other naming layouts");
		for (const auto name : {"h2_gfl_m4a1_viewbody", "h2_gfl_ump45_body", "h2_gfl_m4_head", "gfl_m40_body", "body_m4", "h2_gfl_m4_viewhands"})
			check(model_score("h2_gfl_m4_viewhands", name) == 0, "body selection rejects a mod's other characters");
		for (const auto hands : {"viewhands", "viewhands_player", "h2_viewhands", ""})
			check(counterpart_score(hands, "viewbody") == 0 && counterpart_score(hands, "h2_gfl_ump9_body") == 0, "unnamed hands select nothing");

		constexpr std::array<std::uint8_t, 12> store{0xc7, 0x83, 0x10, 0x02, 0, 0, 0x40, 0, 0, 0x01, 0x48, 0x8b};
		constexpr std::array<std::uint8_t, 12> twice{0xb8, 0x40, 0, 0, 0x01, 0xb9, 0x40, 0, 0, 0x01, 0x90, 0x90};
		constexpr std::array<std::uint8_t, 12> other{0xc7, 0x83, 0x10, 0x02, 0, 0, 0x40, 0, 0, 0x02, 0x48, 0x8b};
		check(find_shadow_mask(store) == 6 && !find_shadow_mask(twice) && !find_shadow_mask(other) && !find_shadow_mask({}),
			"shadow mask lookup accepts one exact operand");

		{
			using namespace vr::gameplay::lamp_shadow;
			constexpr unsigned lamps = 37; // Rows do not start on a word boundary.
			std::vector<std::uint32_t> table(table_words(lamps), 0xa5a5a5a5u);
			const auto before = table;
			const auto get = [&](unsigned object, unsigned lamp_number) { const auto bit = bit_index(object, lamp_number, lamps); return (table[bit / 32] >> (bit % 32)) & 1u; };
			bool stored = true;
			for (unsigned i = 0; i < lamps; ++i) stored &= set(table, 4012, i, lamps, i % 3 == 0);
			for (unsigned i = 0; i < lamps; ++i) stored &= get(4012, i) == (i % 3 == 0);
			check(stored, "lamp links are stored per object and lamp");
			std::size_t foreign{};
			for (std::size_t bit = 0; bit < table.size() * 32; ++bit)
				if ((bit < bit_index(4012, 0, lamps) || bit >= bit_index(4013, 0, lamps)) &&
					(((table[bit / 32] ^ before[bit / 32]) >> (bit % 32)) & 1)) ++foreign;
			check(!foreign, "linking one object leaves every other object's lamps alone");
			check(set(table, scene_objects - 1, lamps - 1, lamps, true) && !set(table, scene_objects, 0, lamps, true) &&
				!set(table, 1, lamps, lamps, true) && !set(std::span(table).first(8), 1, 0, lamps, true), "lamp links stay inside the table");
			const lamp l{{100, 0, 50}, 200};
			check(reaches(l, {100, 240, 50}, 48) && !reaches(l, {100, 250, 50}, 48) && !reaches(l, {NAN, 0, 0}, 48), "only lamps in range are linked");
		}
	}
}
