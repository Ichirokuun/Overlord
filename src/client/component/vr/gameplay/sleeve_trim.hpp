#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

// The tracked hands draw their own sleeves. Where one begins, the visible body's
// sleeve has to end: two sleeves around one arm show through each other.
// Engine-independent; positions are model space, in the bind pose.
namespace vr::gameplay::sleeve_trim
{
	using point = std::array<float, 3>;
	using bone_set = std::array<bool, 256>;
	inline float dot(const point& a, const point& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
	inline point minus(const point& a, const point& b) noexcept { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }

	struct arm
	{
		point shoulder{}, along{}; // Unit direction from shoulder to elbow.
		float length{}, end{};     // The body's sleeve stops `end` past the shoulder.
		bone_set upper{}, lower{}; // Everything below the shoulder; below the elbow.
		[[nodiscard]] float distance(const point& p) const noexcept { return dot(minus(p, shoulder), along); }
	};
	inline std::optional<arm> make_arm(const point& shoulder, const point& elbow) noexcept
	{
		const auto d = minus(elbow, shoulder);
		const float length = std::sqrt(dot(d, d));
		if (!std::isfinite(length) || length < 2) return {};
		return arm{shoulder, {d[0] / length, d[1] / length, d[2] / length}, length, length};
	}

	// H2 blend stream: vertices grouped by influence count, each with its first
	// bone offset, then (offset, weight) pairs. Calls visit(vertex, bone, weight).
	template <class Visit>
	bool visit_weights(std::span<const std::int16_t, 8> counts, std::span<const std::uint16_t> blend,
		std::size_t vertices, unsigned bones, Visit&& visit)
	{
		std::size_t words{}, total{};
		for (std::size_t i = 0; i < 8; ++i)
		{
			if (counts[i] < 0) return false;
			total += counts[i];
			words += counts[i] * (2 * i + 1);
		}
		if (!vertices || total != vertices || words != blend.size() || !bones || bones > 256) return false;
		for (std::size_t at = 0, vertex = 0, extra = 0; extra < 8; ++extra)
			for (int n = 0; n < counts[extra]; ++n, ++vertex, at += 2 * extra + 1)
			{
				float rest = 1;
				for (std::size_t k = 0; k <= extra; ++k)
				{
					const unsigned offset = blend[at + (k ? 2 * k - 1 : 0)];
					if (offset % 64 || offset / 64 >= bones) return false;
					if (!k) continue;
					const float weight = static_cast<float>(blend[at + 2 * k]) / 65535.f;
					rest -= weight;
					visit(vertex, offset / 64, weight);
				}
				visit(vertex, blend[at] / 64u, std::max(rest, 0.f));
			}
		return true;
	}

	// Where a sleeve goes all the way round the arm, looking from the shoulder: the
	// first vertex on each side counts and the last of the sides decides. A strap or
	// a slanted edge that starts earlier does not make a closed sleeve.
	class start
	{
		static constexpr std::size_t sides = 6;
		std::array<float, sides> first_{};
	public:
		start() noexcept { first_.fill(std::numeric_limits<float>::infinity()); }
		void add(const arm& a, const point& p) noexcept
		{
			const float at = a.distance(p);
			const auto from = minus(p, a.shoulder);
			const point out{from[0] - a.along[0] * at, from[1] - a.along[1] * at, from[2] - a.along[2] * at};
			const point axis = std::abs(a.along[2]) < .8f ? point{0, 0, 1} : point{1, 0, 0};
			const float lean = dot(axis, a.along);
			const point u{axis[0] - a.along[0] * lean, axis[1] - a.along[1] * lean, axis[2] - a.along[2] * lean};
			const point v{a.along[1] * u[2] - a.along[2] * u[1], a.along[2] * u[0] - a.along[0] * u[2], a.along[0] * u[1] - a.along[1] * u[0]};
			const float angle = std::atan2(dot(out, v), dot(out, u)) + 3.14159265f;
			if (!std::isfinite(angle) || !std::isfinite(at)) return;
			auto& side = first_[std::min(static_cast<std::size_t>(angle / 6.28318531f * sides), sides - 1)];
			side = std::min(side, at);
		}
		[[nodiscard]] std::optional<float> closed() const noexcept
		{
			const float last = *std::max_element(first_.begin(), first_.end());
			if (!std::isfinite(last)) return {};
			return last;
		}
	};

	// Slides under the tracked sleeve a little, but always leaves a shoulder and
	// never reaches the elbow, where the two arms bend differently.
	inline float body_end(std::optional<float> tracked_start, float length) noexcept
	{
		constexpr float overlap = 1.f, unknown = 3.2f;
		return std::clamp(tracked_start ? *tracked_start + overlap : unknown, 2.f, std::max(2.f, length * .75f));
	}

	struct result
	{
		bool valid{};
		unsigned removed{}, moved{};
		std::vector<std::uint16_t> triangles;
	};
	// Drops triangles entirely past an arm's end. Those crossing it keep their near
	// side; their far corners move onto the edge in `positions`, giving a clean cuff.
	// Triangles touching a bone in `gone` (a head) are dropped without an edge.
	inline result trim(std::span<const arm> arms, std::span<const std::int16_t, 8> counts, std::span<const std::uint16_t> blend,
		std::span<const std::uint16_t> triangles, unsigned bones, std::span<point> positions,
		const bone_set& gone = {})
	{
		if (triangles.empty() || triangles.size() % 3 || arms.size() > 2) return {};
		std::array<std::vector<float>, 2> upper, lower;
		std::vector<float> without(positions.size());
		for (std::size_t i = 0; i < arms.size(); ++i) { upper[i].resize(positions.size()); lower[i].resize(positions.size()); }
		if (!visit_weights(counts, blend, positions.size(), bones, [&](std::size_t vertex, unsigned bone, float weight)
			{
				if (gone[bone]) without[vertex] += weight;
				for (std::size_t i = 0; i < arms.size(); ++i)
				{
					if (arms[i].upper[bone]) upper[i][vertex] += weight;
					if (arms[i].lower[bone]) lower[i][vertex] += weight;
				}
			})) return {};
		std::vector<std::int8_t> past(positions.size(), -1); // Arm whose end the vertex is past.
		for (std::size_t v = 0; v < positions.size(); ++v)
			for (std::size_t i = 0; i < arms.size(); ++i)
				if (lower[i][v] >= .5f || (upper[i][v] >= .5f && arms[i].distance(positions[v]) > arms[i].end)) past[v] = static_cast<std::int8_t>(i);
		result out;
		std::vector<bool> move(positions.size());
		for (std::size_t t = 0; t < triangles.size(); t += 3)
		{
			unsigned count{};
			bool drop{};
			for (std::size_t k = 0; k < 3; ++k)
			{
				if (triangles[t + k] >= positions.size()) return {};
				count += past[triangles[t + k]] >= 0;
				drop |= without[triangles[t + k]] >= .25f;
			}
			if (drop || count == 3) { ++out.removed; continue; }
			for (std::size_t k = 0; k < 3; ++k)
			{
				out.triangles.push_back(triangles[t + k]);
				if (past[triangles[t + k]] >= 0) move[triangles[t + k]] = true;
			}
		}
		for (std::size_t v = 0; v < positions.size(); ++v)
		{
			if (!move[v]) continue;
			const auto& a = arms[static_cast<std::size_t>(past[v])];
			if (const float back = a.distance(positions[v]) - a.end; back > 0)
			{
				for (std::size_t axis = 0; axis < 3; ++axis) positions[v][axis] -= a.along[axis] * back;
				++out.moved;
			}
		}
		out.valid = true;
		return out;
	}
}
