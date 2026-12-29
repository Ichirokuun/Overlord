#pragma once
#include "component/vr/gameplay/sleeve_trim.hpp"

namespace sleeve_trim_tests
{
	template <class Check> void run(Check check)
	{
		using namespace vr::gameplay::sleeve_trim;
		// Bones: 0 chest, 1 shoulder, 2 elbow. An arm along +x from (5,0,50), 12 long:
		// rings every 2 units from the chest to the wrist, eight vertices each.
		constexpr int around = 8, rings = 14;
		const point shoulder{5, 0, 50}, elbow{17, 0, 50};
		auto a = *make_arm(shoulder, elbow);
		a.upper[1] = a.upper[2] = a.lower[2] = true;
		const auto tube = [&](float radius)
		{
			std::vector<point> out;
			for (int r = 0; r < rings; ++r) for (int i = 0; i < around; ++i)
				out.push_back({3 + 2.f * r, radius * std::cos(i * .785398f), 50 + radius * std::sin(i * .785398f)});
			return out;
		};
		// One influence each: ring 0 chest, up to the elbow shoulder, then elbow.
		std::array<std::int16_t, 8> counts{around * rings};
		std::vector<std::uint16_t> blend;
		for (int r = 0; r < rings; ++r) for (int i = 0; i < around; ++i) blend.push_back(r == 0 ? 0 : r < 8 ? 64 : 128);
		std::vector<std::uint16_t> faces;
		for (int r = 0; r + 1 < rings; ++r) for (int i = 0; i < around; ++i)
		{
			const auto at = [&](int ring, int side) { return std::uint16_t(ring * around + side % around); };
			for (const auto v : {at(r, i), at(r + 1, i), at(r, i + 1), at(r, i + 1), at(r + 1, i), at(r + 1, i + 1)}) faces.push_back(v);
		}

		auto cut = tube(2);
		a.end = 5; // x = 10, between rings 3 (x = 9) and 4 (x = 11).
		const auto original = cut;
		const auto trimmed = trim({&a, 1}, counts, blend, faces, 3, cut);
		check(trimmed.valid && trimmed.moved == around && trimmed.removed == unsigned(9 * around * 2), "the sleeve ends in one ring");
		bool edge = true, near_side = true, inside = true;
		for (const auto v : trimmed.triangles) inside &= v < 5 * around && cut[v][0] < 10.001f;
		for (int i = 0; i < around; ++i) edge &= std::abs(cut[4 * around + i][0] - 10) < .001f && cut[4 * around + i][1] == original[4 * around + i][1];
		for (int v = 0; v < 4 * around; ++v) near_side &= cut[v] == original[v];
		check(inside && edge, "nothing of the body's arm is left past the cuff, and the cuff is even");
		check(near_side, "the shoulder keeps its shape");

		// A bent bind pose brings the forearm back beside the shoulder: still removed.
		auto bent = tube(2);
		for (int v = 8 * around; v < rings * around; ++v) bent[v][0] = 7;
		const auto folded = trim({&a, 1}, counts, blend, faces, 3, bent);
		check(folded.valid && std::none_of(folded.triangles.begin(), folded.triangles.end(), [](auto v) { return v >= 8 * around; }), "a bent forearm is removed too");

		// The other arm and the chest are untouched.
		auto other = a;
		other.upper = other.lower = {};
		auto rest = tube(2);
		const auto untouched = trim({&other, 1}, counts, blend, faces, 3, rest);
		check(untouched.valid && !untouched.removed && !untouched.moved && untouched.triangles == faces && rest == original, "an arm only changes its own vertices");

		bone_set chest{};
		chest[0] = true;
		auto headless = tube(2);
		const auto removed = trim({&a, 1}, counts, blend, faces, 3, headless, chest);
		check(removed.valid && std::none_of(removed.triangles.begin(), removed.triangles.end(), [](auto v) { return v < around; }) && removed.removed == trimmed.removed + 2 * around,
			"other hidden bones take every triangle they touch");

		// Shared vertices: half weight on the arm counts, less does not.
		const std::array<std::int16_t, 8> mixed_counts{0, 4};
		const std::vector<std::uint16_t> mixed{0, 64, 40000, 0, 64, 40000, 0, 64, 40000, 0, 64, 20000};
		std::vector<point> corners{{14, 0, 50}, {14, 1, 50}, {14, 0, 51}, {14, 1, 51}};
		const std::vector<std::uint16_t> two{0, 1, 2, 1, 2, 3};
		const auto shared = trim({&a, 1}, mixed_counts, mixed, two, 3, corners);
		check(shared.valid && shared.removed == 1 && shared.triangles == std::vector<std::uint16_t>{1, 2, 3} && corners[3][0] == 14 && corners[1][0] == 10,
			"the main bone of a shared vertex decides");

		// Where the tracked sleeve closes, with an early strap on one side.
		start full, strap, open;
		for (int r = 0; r < 6; ++r) for (int i = 0; i < around; ++i)
		{
			const auto p = tube(1.8f)[(r + 2) * around + i]; // From x = 7, 2 past the shoulder.
			full.add(a, p); strap.add(a, p);
			if (i < 4) open.add(a, p);
		}
		strap.add(a, {5.5f, 1.8f, 50});
		check(full.closed() && std::abs(*full.closed() - 2) < .001f, "the start of a tracked sleeve is measured from the shoulder");
		check(strap.closed() && std::abs(*strap.closed() - 2) < .001f, "a strap does not count as a sleeve");
		check(!open.closed() && !start{}.closed(), "an open or missing sleeve has no start");
		check(body_end(2.f, 12) == 3 && body_end(-4.f, 12) == 2 && body_end(11.f, 12) == 9 && body_end({}, 12) > 2 && body_end({}, 12) < 9,
			"the body keeps a shoulder and stops before the elbow");

		auto positions = tube(2);
		auto bad = blend;
		bad[5] = 65;
		check(!trim({&a, 1}, counts, bad, faces, 3, positions).valid && !trim({&a, 1}, counts, std::span(blend).first(9), faces, 3, positions).valid, "damaged weights are refused");
		auto outside = faces;
		outside[4] = around * rings;
		check(!trim({&a, 1}, counts, blend, outside, 3, positions).valid && positions == original, "damaged triangles are refused without changes");
		check(!make_arm(shoulder, shoulder) && !make_arm(shoulder, {std::numeric_limits<float>::quiet_NaN(), 0, 0}), "an arm needs a length");
	}
}
