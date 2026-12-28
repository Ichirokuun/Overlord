#pragma once
#include "component/vr/head_pose_bridge.hpp"
#include "component/vr/gameplay/roomscale_movement_policy.hpp"
#include "test_support.hpp"
#include <limits>
#include <vector>

namespace roomscale_body_tests
{
	namespace movement = vr::gameplay::roomscale_movement;
	using vec = std::array<float, 3>;
	using vr::tests::require;

	// Axis-aligned solids; the swept player and head are boxes as well.
	struct solid { vec low{}, high{}; };
	struct world
	{
		std::vector<solid> solids;
		mutable unsigned traces{};
		movement::sweep_hit sweep(vec from, vec to, vec low, vec high) const
		{
			++traces;
			movement::sweep_hit best;
			for (const auto& s : solids)
			{
				float enter = -1e9f, leave = 1e9f; vec normal{}; bool apart{}, inside = true;
				for (unsigned i = 0; i < 3; ++i)
				{
					const float a = s.low[i] - high[i], b = s.high[i] - low[i], move = to[i] - from[i];
					if (from[i] <= a || from[i] >= b) inside = false;
					if (std::abs(move) < 1e-7f) { if (from[i] <= a || from[i] >= b) apart = true; continue; }
					const float t0 = ((move > 0 ? a : b) - from[i]) / move, t1 = ((move > 0 ? b : a) - from[i]) / move;
					if (t0 > enter) { enter = t0; normal = {}; normal[i] = move > 0 ? -1.f : 1.f; }
					leave = std::min(leave, t1);
				}
				if (inside) { best.startsolid = true; best.fraction = 0; return best; }
				if (!apart && enter >= 0 && enter < leave && enter < best.fraction) { best.fraction = enter; best.normal = normal; }
			}
			return best;
		}
		movement::result move(movement::request in) const
		{
			const float r = in.capsule_radius, h = std::min(movement::head_radius_meters * in.units_per_meter, r * .5f);
			return movement::resolve(in,
				[&](vec a, vec b) { return sweep(a, b, {-r, -r, 0}, {r, r, in.capsule_height}); },
				[&](vec a, vec b) { return sweep(a, b, {-h, -h, -h}, {h, h, h}); });
		}
	};
	inline world floor_world() { return {{{{-1000, -1000, -10}, {1000, 1000, 0}}}}; }
	inline movement::request standing(vec residual)
	{
		return {.origin = {0, 0, .125f}, .residual = residual, .units_per_meter = 40, .head_height = 60,
			.capsule_radius = 15, .capsule_height = 70, .step_height = 18, .grounded = true};
	}
	inline bool near(float a, float b, float tolerance = .3f) { return std::abs(a - b) <= tolerance; }

	inline void expect_collision_policy()
	{
		{
			const auto open = floor_world();
			auto out = open.move(standing({3.9f, 0, 0}));
			require(!out.moved && open.traces == 0 && out.consumed == vec{}, "head sway inside the dead zone costs no collision work");
			out = open.move(standing({24, 0, 0}));
			require(out.moved && near(out.origin[0], 20, .01f) && near(out.consumed[0], 20, .01f) && out.origin[2] == .125f,
				"physical step moves the capsule to the head and keeps native floor clearance");
			out = open.move(standing({400, 0, 0}));
			require(near(out.origin[0], 40, .01f) && near(400 - out.consumed[0], 28, .01f) && out.restrained,
				"tracking jump is capped and cannot leave the head far from the capsule");
			auto broken = standing({24, 0, 0}); broken.units_per_meter = 0;
			require(!open.move(broken).moved, "invalid world scale is ignored");
			broken = standing({std::numeric_limits<float>::quiet_NaN(), 0, 0});
			require(!open.move(broken).moved, "invalid head displacement is ignored");
		}
		{
			auto wall = floor_world(); wall.solids.push_back({{30, -1000, 0}, {40, 1000, 200}});
			auto out = wall.move(standing({60, 0, 0}));
			require(out.blocked && out.origin[0] < 15 && near(out.origin[0], 15), "capsule stops at a wall");
			require(out.restrained && 60 - out.consumed[0] + out.origin[0] <= 30 - 4.7f, "head stays on the player's side of the wall");
			out = wall.move(standing({40, 30, 0}));
			require(out.origin[1] > 20 && out.origin[0] < 15, "diagonal physical movement slides along the wall");
			auto pressed = standing({14, 0, 0}); pressed.origin[0] = 14.875f;
			for (int i = 0; i < 50; ++i) { const auto next = wall.move(pressed); pressed.origin = next.origin; }
			require(pressed.origin[0] < 15, "repeated pushing cannot creep through a wall");
		}
		{
			auto cover = floor_world(); cover.solids.push_back({{30, -1000, 0}, {36, 1000, 40}});
			const auto out = cover.move(standing({40, 0, 0}));
			require(out.origin[0] < 15 && near(40 - out.consumed[0] + out.origin[0], 40, .01f), "head can lean over low cover");
		}
		{
			auto stairs = floor_world(); stairs.solids.push_back({{20, -1000, 0}, {1000, 1000, 12}});
			auto out = stairs.move(standing({30, 0, 0}));
			require(out.moved && near(out.origin[0], 26, .1f) && near(out.origin[2], 12, .2f), "physical walking climbs a native-height step");
			auto down = standing({-50, 0, 0}); down.origin = {40, 0, 12.125f};
			out = stairs.move(down);
			require(out.origin[0] < 5 && near(out.origin[2], 0, .2f), "physical walking descends a native-height step");
			stairs.solids.back().high[2] = 30;
			require(stairs.move(standing({30, 0, 0})).origin[0] < 5.1f, "taller ledges stay blocked");
			auto prone = standing({30, 0, 0}); prone.step_height = 10; stairs.solids.back().high[2] = 12;
			require(stairs.move(prone).origin[0] < 5.1f, "prone uses its smaller step");
		}
		{
			world ledge{{{{-1000, -1000, -10}, {0, 1000, 0}}}};
			auto edge = standing({20, 0, 0}); edge.origin[0] = 10;
			auto out = ledge.move(edge);
			require(!out.moved && out.unsupported && out.origin == edge.origin && out.consumed == vec{}, "leaning over a ledge cannot drop the player");
			edge.grounded = false;
			out = ledge.move(edge);
			require(out.moved && out.origin[2] == edge.origin[2], "airborne following keeps native vertical motion");
		}
		{
			auto stuck = floor_world(); stuck.solids.push_back({{-5, -5, 0}, {5, 5, 70}});
			const auto out = stuck.move(standing({20, 0, 0}));
			require(!out.moved && out.origin == standing({}).origin, "an embedded capsule is left to native recovery");
		}
	}

	// Commands, replayed prediction, a delayed server and the camera, in one world.
	struct session
	{
		using lane = vr::game_view::roomscale_body::lane;
		using pose = vr::head_pose_bridge::tracking_pose;
		static constexpr vr::head_pose_bridge::matrix3 identity{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
		world map = floor_world();
		vec predicted{0, 0, .125f}, server = predicted;
		int time = 100, server_time = 100;
		std::vector<int> pending;
		vec head_meters{0, 1.65f, 0}; // Tracking space: +X right, +Y up, -Z forward.
		float yaw{};

		void track(vec head) { head_meters = head; vr::head_pose_bridge::publish_tracking_pose({head, identity}); }
		void pmove(vec& origin, int end, lane which)
		{
			vr::head_pose_bridge::body_step step;
			if (!vr::head_pose_bridge::prepare_body_step(end, which, step)) { vr::head_pose_bridge::hold_body_step(end, which); return; }
			auto in = standing(step.residual_units);
			in.origin = origin; in.units_per_meter = step.units_per_meter; in.head_height = 60 + step.head_height_units;
			const auto out = map.move(in);
			if (vr::head_pose_bridge::commit_body_step(end, which, step, out.consumed)) origin = out.origin;
		}
		void command()
		{
			float angles[3]{0, yaw, 0}; const float delta[3]{};
			require(vr::head_pose_bridge::apply_game_view(angles, delta), "session command accepts tracking");
			vr::head_pose_bridge::record_game_command(++time);
			pending.push_back(time);
		}
		void run_server(std::size_t keep = 0)
		{
			while (pending.size() > keep) { server_time = pending.front(); pmove(server, server_time, lane::server); pending.erase(pending.begin()); }
		}
		// Native prediction replays every unacknowledged command from the snapshot.
		void predict() { predicted = server; for (int end : pending) pmove(predicted, end, lane::client); }
		vec camera()
		{
			const float r = yaw * vr::pose_filter::radians, c = std::cos(r), s = std::sin(r);
			float origin[3]{predicted[0], predicted[1], predicted[2] + 60}, axis[3][3]{{c, s, 0}, {-s, c, 0}, {0, 0, 1}}, angles[3]{0, yaw, 0};
			require(vr::head_pose_bridge::apply_camera(origin, axis, time, angles), "session camera composes");
			return {origin[0], origin[1], origin[2]};
		}
		vec frame(std::size_t server_lag = 3) { command(); run_server(server_lag); predict(); return camera(); }
	};
	inline void start_session(session& s)
	{
		using namespace vr::head_pose_bridge;
		reset(); configure_target(true); set_enabled(true); set_world_scale(40); set_body_following(true);
		s.track(s.head_meters); s.frame();
	}
	inline float gap(vec a, vec b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }

	inline void expect_body_following()
	{
		{
			session s; start_session(s);
			for (int i = 1; i <= 60; ++i)
			{
				s.track({-.02f * i, 1.65f, -.03f * i});
				const auto view = s.frame(i % 5);
				require(gap(view, {1.2f * i, .8f * i, 0}) < .02f, "capsule following never moves or doubles the physical view");
				require(gap(view, s.predicted) < 4.05f, "native capsule stays below the physically moving head");
			}
			s.run_server(); s.predict();
			require(gap(s.server, s.predicted) < .001f, "server and prediction agree on the followed position");
			const auto held = s.predicted;
			for (int i = 0; i < 20; ++i) s.frame();
			require(gap(held, s.predicted) < .01f, "a still head does not keep moving the capsule");

			const auto before = s.camera();
			for (float turn : {30.f, 60.f, 90.f}) { s.yaw = turn; require(gap(s.frame(), before) < .02f, "turning after walking still pivots about the head"); }
			require(gap(held, s.predicted) < .05f, "turning does not drag the capsule");
			auto head = s.head_meters; head[2] -= .5f; s.track(head);
			const auto after = s.frame();
			require(near(after[1] - before[1], 20, .05f) && near(after[0], before[0], .05f), "walking after a turn follows the new heading");
			require(gap(after, s.predicted) < 4.05f, "capsule follows along the new heading");

			vr::head_pose_bridge::request_recenter(); s.track(s.head_meters);
			require(gap(s.frame(), s.predicted) < .01f, "recenter puts the view back above the capsule");

			// Old targets must not act on a timeline which a checkpoint rolled back.
			s.time = 50; s.pending.clear(); s.server = s.predicted = {0, 0, .125f};
			vr::head_pose_bridge::reset_game_view();
			require(gap(s.frame(), s.predicted) < .01f && gap(s.predicted, {0, 0, 0}) < .01f, "checkpoint load starts with the capsule below the head");
		}
		{
			session s; s.map.solids.push_back({{60, -1000, 0}, {70, 1000, 200}}); start_session(s);
			for (int i = 1; i <= 80; ++i)
			{
				s.track({0, 1.65f, -.03f * i});
				require(s.frame()[0] < 60 - 4.7f + 1.3f, "walking into a wall does not put the view through it");
			}
			require(s.predicted[0] < 45, "walking into a wall does not put the capsule through it");
			const auto blocked = s.camera();
			s.track({0, 1.65f, -.03f * 80 + .2f});
			require(near(blocked[0] - s.frame()[0], 8, .1f), "stepping back leaves the wall immediately");
		}
		{
			session s; start_session(s);
			s.track({0, 1.65f, -1}); const auto before = s.frame();
			// Commands already predicted with following on are replayed with it off.
			vr::head_pose_bridge::set_body_following(false);
			require(gap(s.frame(), before) < .02f, "switching the option off keeps the current view");
			s.run_server(); s.predict(); const auto body = s.predicted;
			s.track({0, 1.65f, -1.5f}); s.frame();
			require(gap(s.predicted, body) < .01f, "option off restores thumbstick-only movement");
		}
		{
			// Leaving an authored camera must not reveal the distance walked during it.
			session s; start_session(s);
			float origin[3]{0, 0, 60}, axis[3][3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, angles[3]{};
			s.track({0, 1.65f, -2});
			require(vr::head_pose_bridge::apply_camera(origin, axis, s.time, angles,
				{vr::game_view::camera_profiles::vehicle, 7, 7}), "authored camera composes");
			const auto body = s.predicted;
			require(gap(s.frame(), body) < .05f && gap(s.predicted, body) < .05f, "gameplay resumes above the capsule after an authored camera");
		}
		vr::head_pose_bridge::set_body_following(false);
		vr::head_pose_bridge::reset();
	}
}

inline void expect_roomscale_body_following()
{
	roomscale_body_tests::expect_collision_policy();
	roomscale_body_tests::expect_body_following();
}
