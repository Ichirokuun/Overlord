#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// The player's head as a shadow: which loaded model it is, how that model's
// skeleton follows the body and the headset, and how hair follows the head.
// Engine-independent; MWR-VR and Overlord use the same file.
namespace vr::gameplay::shadow_head
{
	using vec = std::array<float, 3>;
	using quat = std::array<float, 4>; // x, y, z, w
	struct joint { quat rotation{0, 0, 0, 1}; vec position{}; };

	namespace detail
	{
		inline vec add(vec a, const vec& b) noexcept { for (int i = 0; i < 3; ++i) a[i] += b[i]; return a; }
		inline vec sub(vec a, const vec& b) noexcept { for (int i = 0; i < 3; ++i) a[i] -= b[i]; return a; }
		inline vec scale(vec a, float s) noexcept { for (float& x : a) x *= s; return a; }
		inline float dot(const vec& a, const vec& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
		inline vec cross(const vec& a, const vec& b) noexcept
		{ return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
		inline vec unit(const vec& a) noexcept
		{ const float n = std::sqrt(dot(a, a)); return n > 1e-6f ? scale(a, 1 / n) : vec{}; }
		inline quat normalize(quat q) noexcept
		{
			float n{};
			for (float x : q) n += x * x;
			if (!(n > 1e-12f)) return {0, 0, 0, 1};
			n = 1 / std::sqrt(n);
			for (float& x : q) x *= n;
			return q;
		}
		inline quat conjugate(const quat& q) noexcept { return {-q[0], -q[1], -q[2], q[3]}; }
		// Applies b first, then a.
		inline quat multiply(const quat& a, const quat& b) noexcept
		{
			return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
				a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
		}
		inline vec rotate(const quat& q, const vec& v) noexcept
		{
			const vec u{q[0], q[1], q[2]};
			const auto t = scale(cross(u, v), 2);
			return add(add(v, scale(t, q[3])), cross(u, t));
		}
		inline quat axis_angle(const vec& axis, float angle) noexcept
		{ const float s = std::sin(angle * .5f); return {axis[0] * s, axis[1] * s, axis[2] * s, std::cos(angle * .5f)}; }
		inline quat blend(const quat& a, quat b, float t) noexcept
		{
			float d{};
			for (int i = 0; i < 4; ++i) d += a[i] * b[i];
			for (int i = 0; i < 4; ++i) b[i] = a[i] * (1 - t) + (d < 0 ? -b[i] : b[i]) * t;
			return normalize(b);
		}
		// The rotation which turns these perpendicular directions into +x, +y and +z.
		inline quat upright(const vec& forward, const vec& left, const vec& up) noexcept
		{
			const float trace = forward[0] + left[1] + up[2];
			quat q;
			if (trace > 0) q = {up[1] - left[2], forward[2] - up[0], left[0] - forward[1], 1 + trace};
			else if (forward[0] >= left[1] && forward[0] >= up[2])
				q = {1 + forward[0] - left[1] - up[2], forward[1] + left[0], up[0] + forward[2], up[1] - left[2]};
			else if (left[1] >= up[2])
				q = {forward[1] + left[0], 1 - forward[0] + left[1] - up[2], left[2] + up[1], forward[2] - up[0]};
			else q = {up[0] + forward[2], left[2] + up[1], 1 - forward[0] - left[1] + up[2], left[0] - forward[1]};
			return normalize(q);
		}
		// The model axis closest to a direction. Models are authored along their axes.
		inline vec nearest_axis(const vec& v, const vec& excluded = {}) noexcept
		{
			int best{-1};
			for (int i = 0; i < 3; ++i) if (std::abs(excluded[i]) < .5f && (best < 0 || std::abs(v[i]) > std::abs(v[best]))) best = i;
			vec out{};
			out[best] = v[best] < 0 ? -1.f : 1.f;
			return out;
		}
	}

	// ---- Which model ----

	// Mod hands are named "<character>_viewhands..."; native ones "viewhands_...".
	inline std::string_view character(std::string_view hands) noexcept
	{
		const auto split = hands.find("viewhands");
		return split == std::string_view::npos ? std::string_view{} : hands.substr(0, split);
	}
	// "h2_gfl_ump9_" and "s1_gfl_mp7_" are both of the "gfl" family: the engine
	// tag only says which game's format the model was made for.
	inline std::string_view family(std::string_view name) noexcept
	{
		for (const std::string_view engine : {"h1_", "h2_", "s1_", "iw7_"})
			if (name.starts_with(engine)) { name.remove_prefix(engine.size()); break; }
		const auto end = name.find('_');
		// One word before the marker is a character without a family.
		return end == std::string_view::npos || end + 1 >= name.size() ? std::string_view{} : name.substr(0, end);
	}
	inline constexpr int own_head = 1000;
	// Zero: not a head for these mod hands. Some mod characters have no head
	// model; another character of the same mod is closer than any soldier.
	inline int mod_head_score(std::string_view hands, std::string_view model, bool has_hair) noexcept
	{
		const auto who = character(hands);
		constexpr std::string_view part{"_head"};
		if (who.empty() || !model.ends_with(part)) return 0;
		if (model.size() == who.size() + part.size() - 1 && model.starts_with(who)) return own_head;
		const auto kin = family(who);
		if (kin.empty() || family(model) != kin) return 0;
		// Preferred stand-in: a playable character with separate long hair in both GFL mods.
		return 100 + (has_hair ? 50 : 0) + (model.ends_with("_gfl_m4a1_head") ? 200 : 0);
	}
	// "..._head" -> "..._hair", which mods attach as a model of its own.
	inline std::string hair_name(std::string_view head)
	{
		constexpr std::string_view part{"_head"};
		return head.ends_with(part) ? std::string(head.substr(0, head.size() - part.size())) + "_hair" : std::string{};
	}

	// ---- Skeleton ----

	enum part : unsigned { chest, neck, head, parts };
	inline constexpr std::array<std::string_view, parts> part_bones{"j_spine4", "j_neck", "j_head"};
	struct bone_source { std::string_view name; int parent{-1}; joint bind{}; };
	struct rig
	{
		unsigned count{};
		std::array<int, parts> bone{-1, -1, -1};
		std::array<std::uint8_t, 256> group{}; // The part each bone moves with.
		std::array<joint, 256> bind{};
		quat upright{0, 0, 0, 1}; // Model space to facing +x with +z up.
		const char* rejection{"not bound"};
		[[nodiscard]] bool valid() const noexcept { return !rejection; }
	};
	// Heads and hair are attached by matching bone names, so their own hierarchy
	// can start anywhere: at the neck, at the head or with a whole skeleton.
	inline rig bind(std::span<const bone_source> bones) noexcept
	{
		using namespace detail;
		rig out;
		const auto reject = [&](const char* why) { out.rejection = why; return out; };
		if (bones.empty() || bones.size() > 254) return reject("unsupported bone count");
		out.count = static_cast<unsigned>(bones.size());
		constexpr std::uint8_t none = 0xff;
		for (unsigned i = 0; i < out.count; ++i)
		{
			const auto& b = bones[i];
			float norm{};
			for (float x : b.bind.rotation) norm += x * x;
			for (float x : b.bind.position) if (!std::isfinite(x) || std::abs(x) > 1e5f) return reject("invalid bind pose");
			if (b.parent >= int(i) || b.parent < -1) return reject("unsupported hierarchy");
			if (!std::isfinite(norm) || norm < .5f || norm > 1.5f) return reject("invalid bind pose");
			out.bind[i] = {normalize(b.bind.rotation), b.bind.position};
			out.group[i] = b.parent < 0 ? none : out.group[b.parent];
			for (unsigned p = 0; p < parts; ++p)
				if (b.name == part_bones[p] && out.bone[p] < 0) { out.bone[p] = int(i); out.group[i] = std::uint8_t(p); }
		}
		const auto lowest = std::find_if(out.bone.begin(), out.bone.end(), [](int b) { return b >= 0; });
		if (lowest == out.bone.end()) return reject("no chest, neck or head bone");
		for (unsigned i = 0; i < out.count; ++i)
			if (out.group[i] == none) out.group[i] = std::uint8_t(lowest - out.bone.begin());

		// Facing: up along the neck, sideways between paired bones (eyes, brows,
		// lips); without pairs, the shared convention that +z of these bones is left.
		const int top = out.bone[head] >= 0 ? out.bone[head] : out.bone[neck] >= 0 ? out.bone[neck] : out.bone[chest];
		auto rise = rotate(out.bind[top].rotation, {1, 0, 0});
		if (out.bone[head] >= 0 && out.bone[neck] >= 0)
			if (const auto along = sub(out.bind[out.bone[head]].position, out.bind[out.bone[neck]].position); dot(along, along) > .25f) rise = along;
		const auto up = nearest_axis(rise);
		vec side{};
		for (unsigned i = 0; i < out.count; ++i)
		{
			const auto name = bones[i].name;
			const auto at = name.rfind("_le");
			if (at == std::string_view::npos || (at + 3 != name.size() && name[at + 3] != '_')) continue;
			for (unsigned k = 0; k < out.count; ++k)
			{
				const auto other = bones[k].name;
				if (other.size() == name.size() && other.substr(0, at) == name.substr(0, at) &&
					other.substr(at, 3) == "_ri" && other.substr(at + 3) == name.substr(at + 3))
					side = add(side, sub(out.bind[i].position, out.bind[k].position));
			}
		}
		if (dot(side, side) < .25f) side = rotate(out.bind[top].rotation, {0, 0, 1});
		const auto left = nearest_axis(side, up);
		out.upright = detail::upright(cross(left, up), left, up);
		out.rejection = nullptr;
		return out;
	}
	// Hair needs a bone it shares with the head.
	inline bool attaches(const rig& accessory, const rig& to) noexcept
	{
		for (unsigned p = 0; p < parts; ++p) if (accessory.bone[p] >= 0 && to.bone[p] >= 0) return accessory.valid() && to.valid();
		return false;
	}

	// ---- Pose ----

	struct turns { std::array<quat, parts> of{{{0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}}}; };
	// The headset's direction, limited to what a neck can do above this body.
	inline turns follow(float body_yaw, const quat& chest_turn, const vec& head_forward, const vec& head_up) noexcept
	{
		using namespace detail;
		const vec ahead{std::cos(body_yaw), std::sin(body_yaw), 0}, aside{-std::sin(body_yaw), std::cos(body_yaw), 0};
		const auto f = unit(head_forward), u = unit(head_up);
		const vec forward{dot(f, ahead), dot(f, aside), f[2]}, top{dot(u, ahead), dot(u, aside), u[2]};
		const float yaw = std::clamp(std::atan2(forward[1], forward[0]), -1.22f, 1.22f);
		const float pitch = std::clamp(std::asin(std::clamp(-forward[2], -.99f, .99f)), -.96f, 1.05f);
		const vec pitched{std::cos(yaw) * std::cos(pitch), std::sin(yaw) * std::cos(pitch), -std::sin(pitch)};
		const vec sideways{-std::sin(yaw), std::cos(yaw), 0};
		const auto above = unit(cross(pitched, sideways));
		const float roll = std::clamp(std::atan2(-dot(top, sideways), dot(top, above)), -.61f, .61f);
		const float heading = body_yaw + yaw;
		const auto level = multiply(axis_angle({-std::sin(heading), std::cos(heading), 0}, pitch), axis_angle({0, 0, 1}, heading));
		turns out;
		out.of[chest] = chest_turn;
		out.of[head] = normalize(multiply(axis_angle(rotate(level, {1, 0, 0}), roll), level));
		out.of[neck] = blend(chest_turn, out.of[head], .45f);
		return out;
	}

	struct targets { std::array<bool, parts> valid{}; std::array<joint, parts> at{}; };
	// Places the chest, neck and head bones of a head model. `base` turns its
	// bind pose into the body's; `pivot` ends up at `where`.
	inline targets solve(const rig& r, const turns& turn, const quat& base, part pivot, const vec& where, float size) noexcept
	{
		using namespace detail;
		targets out;
		int previous{-1};
		for (unsigned p = 0; p < parts; ++p)
		{
			if (r.bone[p] < 0) continue;
			const auto& bind = r.bind[r.bone[p]];
			auto& at = out.at[p];
			if (previous >= 0)
				at.position = add(out.at[previous].position, rotate(turn.of[previous],
					rotate(base, scale(sub(bind.position, r.bind[r.bone[previous]].position), size))));
			at.rotation = normalize(multiply(turn.of[p], multiply(base, bind.rotation)));
			out.valid[p] = true;
			previous = int(p);
		}
		if (!out.valid[pivot]) for (unsigned p = 0; p < parts; ++p) if (out.valid[p]) pivot = part(p);
		const auto shift = sub(where, out.at[pivot].position);
		for (auto& at : out.at) at.position = add(at.position, shift);
		return out;
	}
	// Every bone of the head, or of hair attached to it, moves with its part.
	inline bool pose(const rig& r, const targets& to, float size, std::span<joint> out) noexcept
	{
		using namespace detail;
		if (!r.valid() || out.size() < r.count) return false;
		std::array<int, parts> use{-1, -1, -1};
		for (unsigned p = 0; p < parts; ++p)
			for (int away = 0; away < int(parts) && use[p] < 0; ++away)
				for (const int q : {int(p) - away, int(p) + away})
					if (q >= 0 && q < int(parts) && r.bone[q] >= 0 && to.valid[q]) { use[p] = q; break; }
		if (use[0] < 0) return false;
		for (unsigned i = 0; i < r.count; ++i)
		{
			const int p = use[r.group[i]];
			const auto& from = r.bind[r.bone[p]];
			const auto turn = normalize(multiply(to.at[p].rotation, conjugate(from.rotation)));
			out[i] = {normalize(multiply(turn, r.bind[i].rotation)),
				add(to.at[p].position, rotate(turn, scale(sub(r.bind[i].position, from.position), size)))};
		}
		return true;
	}
}
