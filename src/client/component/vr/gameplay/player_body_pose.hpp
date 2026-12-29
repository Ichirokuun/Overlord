#pragma once
#include "../spatial_math.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string_view>

// Pose of the player's own visible body. The campaign has no third-person player
// animation to borrow, so the torso hangs from the estimated body anchor, the
// legs reach planted feet, and a small gait steps those feet. Engine-independent.
namespace vr::gameplay::player_body
{
	using namespace spatial_math;
	inline constexpr float radians = .017453292519943295f;
	inline constexpr vec up{0, 0, 1};
	inline constexpr float knee_clearance = 3.f;

	struct bone_definition
	{
		std::string_view name;
		int parent{-1};
		anchor bind{};
	};
	struct limb { int root{-1}, middle{-1}, end{-1}; };
	// Bind transforms are normalized: facing +x, left +y, floor at z=0 and the
	// middle of the hips above the origin.
	struct rig
	{
		int count{}, pelvis{-1}, chest{-1}, head{-1}, spine_count{};
		std::array<int, 3> spine{-1, -1, -1};
		std::array<limb, 2> legs{}, arms{}; // left, right
		std::array<int, 255> parent{}; // Detached branches are joined to the torso; order is arbitrary.
		std::array<anchor, 255> bind{};
		vec shoulders{}, hips{};
		float ankle_height{}, leg_length{}, foot_spread{}, shoulder_half_width{};
		const char* rejection{"not bound"};
		[[nodiscard]] bool valid() const noexcept { return !rejection; }
		[[nodiscard]] bool below(int bone, int root) const noexcept // Includes the root itself.
		{
			for (; bone >= 0; bone = parent[bone]) if (bone == root) return true;
			return false;
		}
	};

	inline quat yaw_rotation(float yaw) noexcept { return {0, 0, std::sin(yaw * .5f), std::cos(yaw * .5f)}; }
	// Positive pitch leans forward: +z turns towards +x.
	inline quat pitch_rotation(float pitch) noexcept { return {0, std::sin(pitch * .5f), 0, std::cos(pitch * .5f)}; }
	inline float smooth(float t) noexcept { t = std::clamp(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
	inline float mix(float a, float b, float t) noexcept { return a + (b - a) * t; }
	inline vec mix(vec a, vec b, float t) noexcept { return add(a, scale(sub(b, a), t)); }
	inline bool finite(vec v) noexcept
	{
		for (float x : v) if (!std::isfinite(x) || std::abs(x) > 1e7f) return false;
		return true;
	}

	inline rig bind_rig(std::span<const bone_definition> bones) noexcept
	{
		rig out;
		const auto reject = [&](const char* reason) { out.rejection = reason; return out; };
		if (bones.empty() || bones.size() > out.bind.size()) return reject("unsupported bone count");
		out.count = static_cast<int>(bones.size());
		for (int i = 0; i < out.count; ++i)
		{
			const auto& b = bones[i];
			float norm{};
			for (float x : b.bind.rotation) norm += x * x;
			if (b.parent >= i || b.parent < (i ? 0 : -1)) return reject("unsupported hierarchy");
			if (!finite(b.bind.position) || !std::isfinite(norm) || norm < .5f || norm > 1.5f) return reject("invalid bind pose");
			out.parent[i] = b.parent;
			out.bind[i] = {b.bind.position, normalize(b.bind.rotation)};
		}
		const auto find = [&](std::string_view name)
		{
			for (int i = 0; i < out.count; ++i) if (bones[i].name == name) return i;
			return -1;
		};
		constexpr std::array<std::array<std::string_view, 6>, 2> names{{
			{"j_hip_le", "j_knee_le", "j_ankle_le", "j_shoulder_le", "j_elbow_le", "j_wrist_le"},
			{"j_hip_ri", "j_knee_ri", "j_ankle_ri", "j_shoulder_ri", "j_elbow_ri", "j_wrist_ri"}}};
		out.pelvis = find("j_mainroot");
		out.head = find("j_head");
		for (const auto name : {"j_spinelower", "j_spineupper", "j_spine4"})
			if (const int i = find(name); i >= 0) out.spine[out.spine_count++] = i;
		if (out.pelvis < 0) return reject("no pelvis");
		const auto below = [&](int bone, int root) { return out.below(bone, root); };
		for (unsigned side = 0; side < 2; ++side)
		{
			std::array<int, 6> found{};
			for (unsigned n = 0; n < 6; ++n)
				if ((found[n] = find(names[side][n])) < 0) return reject("missing limb bone");
			out.legs[side] = {found[0], found[1], found[2]};
			out.arms[side] = {found[3], found[4], found[5]};
			for (const auto& l : {out.legs[side], out.arms[side]})
				if (!below(l.middle, l.root) || !below(l.end, l.middle)) return reject("unsupported limb hierarchy");
			if (!below(out.legs[side].root, out.pelvis)) return reject("legs outside the pelvis");
		}
		int previous = out.pelvis;
		for (int i = 0; i < out.spine_count; ++i)
		{
			if (!below(out.spine[i], previous)) return reject("unsupported spine hierarchy");
			previous = out.spine[i];
		}
		out.chest = previous;
		for (const auto& leg : out.legs)
		{
			if (out.spine_count && below(leg.root, out.spine[0])) return reject("legs inside the spine");
			for (const auto& arm : out.arms) if (below(arm.root, leg.root)) return reject("arms inside a leg");
		}
		// First-person bodies hang both arms from tag_view/tag_torso, beside the
		// pelvis, because scripts animate them with the camera. Join that branch to
		// the chest, and any other loose one to the pelvis. No cycle is possible:
		// the branch starts below the last ancestor it shares with its new parent.
		const auto join = [&](int bone, int body)
		{
			while (out.parent[bone] >= 0 && !below(body, out.parent[bone])) bone = out.parent[bone];
			out.parent[bone] = body;
		};
		for (const auto& arm : out.arms) join(arm.root, out.chest);
		for (int i = 0; i < out.count; ++i) if (!below(out.pelvis, i) && !below(i, out.pelvis)) join(i, out.pelvis);

		const auto at = [&](int bone) { return out.bind[bone].position; };
		auto left = sub(at(out.legs[0].root), at(out.legs[1].root));
		left[2] = 0;
		if (length(left) < 1) return reject("hips are not separated");
		left = unit(left);
		// The left axis is +y when a model faces +x.
		const auto turn = yaw_rotation(-std::atan2(-left[0], left[1]));
		for (int i = 0; i < out.count; ++i) out.bind[i] = compose({{}, turn}, out.bind[i]);
		float ankle{}, toe{};
		int toes{};
		for (unsigned side = 0; side < 2; ++side)
		{
			ankle += at(out.legs[side].end)[2] * .5f;
			if (const int ball = find(side ? "j_ball_ri" : "j_ball_le"); ball >= 0) { toe += at(ball)[2]; ++toes; }
		}
		out.ankle_height = toes == 2 ? std::clamp(ankle - toe * .5f + 1.3f, 2.f, 6.f) : 4.f;
		const auto center = mix(at(out.legs[0].root), at(out.legs[1].root), .5f);
		const vec origin{center[0], center[1], ankle - out.ankle_height};
		for (int i = 0; i < out.count; ++i) out.bind[i].position = sub(out.bind[i].position, origin);
		out.hips = mix(at(out.legs[0].root), at(out.legs[1].root), .5f);
		out.shoulders = mix(at(out.arms[0].root), at(out.arms[1].root), .5f);
		out.shoulder_half_width = std::abs(at(out.arms[0].root)[1] - at(out.arms[1].root)[1]) * .5f;
		out.foot_spread = std::clamp(std::abs(at(out.legs[0].end)[1] - at(out.legs[1].end)[1]) * .5f, 3.f, 6.f);
		// Only a standing bind pose can be used as a rest pose.
		for (const auto& leg : out.legs)
		{
			const auto hip = at(leg.root), knee = at(leg.middle), foot = at(leg.end);
			if (hip[2] - knee[2] < 8 || knee[2] - foot[2] < 8) return reject("bind pose is not standing");
			out.leg_length += (length(sub(knee, hip)) + length(sub(foot, knee))) * .5f;
		}
		if (out.shoulders[2] - out.hips[2] < 8 || out.shoulder_half_width < 3) return reject("bind pose is not upright");
		out.rejection = nullptr;
		return out;
	}

	// The upper arm which the tracked hand draws, in world units.
	struct drawn_arm { bool valid{}; vec shoulder{}, elbow{}; };
	inline bool joins(const drawn_arm& arm, float units_per_meter) noexcept
	{
		return arm.valid && finite(arm.shoulder) && finite(arm.elbow) &&
			length(sub(arm.elbow, arm.shoulder)) > .08f * units_per_meter;
	}
	struct input
	{
		vec eye{};          // Estimated body anchor at neutral eye height, world units.
		float yaw{};        // Estimated body heading, radians.
		float floor{};      // Bottom of the player capsule.
		bool grounded{true};
		float units_per_meter{39.37f};
		float back_meters{.12f};
		float dt{};
		std::array<drawn_arm, 2> arms{}; // left, right
		std::array<float, 2> pull{};     // Draws a sleeve which could not be trimmed back into the torso.
	};
	struct placed_foot { vec position{}; float yaw{}, lift{}, pitch{}; }; // position is on the floor

	struct stance
	{
		vec shoulders{};                    // World target for the middle of the shoulders.
		float pelvis_pitch{}, chest_pitch{};
		float prone{};                      // 0 on the feet, 1 lying down.
	};
	// Height alone selects the posture, so stick crouch, prone and physically
	// ducking behave the same way.
	inline stance make_stance(const rig& r, const input& in) noexcept
	{
		stance out;
		const vec forward{std::cos(in.yaw), std::sin(in.yaw), 0};
		out.shoulders = sub(in.eye, scale(forward, in.back_meters * in.units_per_meter));
		const float standing = r.shoulders[2];
		float height = in.eye[2] - .20f * in.units_per_meter - in.floor;
		// The native eye is lower than a standing model's. Close part of that gap
		// at the neck, which is out of view, instead of permanently bent knees.
		height += std::clamp(standing - height, 0.f, .07f * in.units_per_meter);
		height = std::clamp(height, 4.f, standing);
		out.shoulders[2] = in.floor + height;
		const float h = (height - 4) / (standing - 4);
		const float duck = smooth((.97f - h) / .42f), lie = smooth((.55f - h) / .5f);
		out.chest_pitch = (28 * duck + 60 * lie) * radians;
		out.prone = smooth((out.chest_pitch / radians - 50) / 30);
		out.pelvis_pitch = out.chest_pitch * mix(.45f, 1, out.prone);
		return out;
	}

	class gait
	{
		struct foot
		{
			placed_foot at{};
			vec from{};
			float from_yaw{}, progress{}, duration{};
			std::int64_t window{-1};
			bool swinging{};
		};
		std::array<foot, 2> feet_{};
		vec center_{}, velocity_{};
		float phase_{}, air_{};
		bool valid_{};
		static float wrap(float x) noexcept { return std::remainder(x, 6.283185307f); }
		static vec home(vec center, float yaw, float spread, unsigned side) noexcept
		{
			const float offset = side ? -spread : spread;
			return {center[0] - std::sin(yaw) * offset, center[1] + std::cos(yaw) * offset, center[2]};
		}
		static float toe_out(unsigned side) noexcept { return (side ? -8.f : 8.f) * radians; }
		static void begin(foot& f, float duration) noexcept
		{
			f.swinging = true; f.progress = 0; f.duration = std::max(duration, .12f);
			f.from = f.at.position; f.from_yaw = f.at.yaw;
		}
	public:
		void reset() noexcept { *this = {}; }
		[[nodiscard]] float air() const noexcept { return air_; }
		[[nodiscard]] vec velocity() const noexcept { return velocity_; }
		// center is the balance point on the floor. Planted feet stay where they
		// are in the world until their next step, so turning does not slide them.
		std::array<placed_foot, 2> update(vec center, float yaw, bool grounded, float spread, float dt) noexcept
		{
			dt = std::isfinite(dt) ? std::clamp(dt, 0.f, .1f) : 0.f;
			vec moved = sub(center, center_);
			moved[2] = 0;
			// A teleport or a long pause starts a new stance.
			if (!valid_ || length(moved) > 48)
			{
				reset();
				valid_ = true;
				for (unsigned i = 0; i < 2; ++i) feet_[i].at = {home(center, yaw, spread, i), yaw + toe_out(i)};
				center_ = center;
				air_ = grounded ? 0.f : 1.f;
			}
			else if (dt > 0)
			{
				velocity_ = mix(velocity_, scale(moved, 1 / dt), 1 - std::exp(-dt / .06f));
				center_ = center;
			}
			air_ = std::clamp(air_ + (grounded ? -dt : dt) / .12f, 0.f, 1.f);
			const float speed = length(velocity_);
			const bool walking = speed > 14 && grounded;
			// Longer, quicker strides with speed; running has a flight phase.
			const float stride = std::min(mix(44, 118, std::clamp((speed - 40) / 240, 0.f, 1.f)), speed / .9f);
			const float cadence = walking ? speed / std::max(stride, 1.f) : 0.f;
			const float planted = mix(.62f, .30f, std::clamp((speed - 90) / 170, 0.f, 1.f));
			phase_ += cadence * dt;
			std::array<placed_foot, 2> out{};
			for (unsigned i = 0; i < 2; ++i)
			{
				auto& f = feet_[i];
				const auto rest = home(center, yaw, spread, i);
				const float heading = yaw + toe_out(i);
				if (!grounded)
				{
					// Airborne feet travel with the body and land underneath it.
					const float follow = 1 - std::exp(-dt / .08f);
					f.swinging = false;
					f.at.position = add(mix(f.at.position, rest, follow), scale(moved, dt > 0 ? 1 - follow : 0.f));
					f.at.yaw += wrap(heading - f.at.yaw) * follow;
				}
				else if (!f.swinging)
				{
					auto error = sub(rest, f.at.position);
					error[2] = 0;
					const float distance = length(error);
					if (walking)
					{
						const float at = phase_ + .5f * static_cast<float>(i), part = at - std::floor(at);
						const auto window = static_cast<std::int64_t>(std::floor(at));
						if (part >= planted && f.window != window)
						{
							f.window = window;
							// Joining late in a window would snap the foot forward.
							if ((1 - part) > (1 - planted) * .4f || distance > stride * .5f) begin(f, (1 - part) / cadence);
						}
					}
					else if (!feet_[1 - i].swinging && (distance > 5.5f || std::abs(wrap(heading - f.at.yaw)) > 32 * radians))
						begin(f, .28f);
				}
				if (f.swinging)
				{
					f.progress = std::min(1.f, f.progress + dt / f.duration);
					const float remaining = (1 - f.progress) * f.duration;
					vec target = rest;
					if (walking)
						target = add(rest, add(scale(velocity_, remaining), scale(velocity_, planted * stride * .5f / speed)));
					const float t = smooth(f.progress);
					f.at.position = mix(f.from, target, t);
					f.at.yaw = f.from_yaw + wrap(heading - f.from_yaw) * t;
					const float arc = std::sin(f.progress * 3.14159265f);
					f.at.lift = arc * mix(2.5f, 7.f, std::clamp(speed / 220, 0.f, 1.f));
					f.at.pitch = arc * (1 - f.progress) * std::clamp(speed / 100, .2f, 1.f) * 55 * radians;
					if (f.progress >= 1) { f.swinging = false; f.at.lift = f.at.pitch = 0; }
				}
				f.at.position[2] = center[2];
				out[i] = f.at;
				out[i].lift += air_ * (i ? 5.f : 2.f);
				out[i].pitch += air_ * 25 * radians;
			}
			return out;
		}
	};

	namespace detail
	{
		// Move a bone and everything below it rigidly.
		inline void carry(const rig& r, int root, anchor target, std::span<anchor> pose) noexcept
		{
			const auto delta = compose(target, inverse(pose[root]));
			for (int i = 0; i < r.count; ++i) if (r.below(i, root)) pose[i] = compose(delta, pose[i]);
		}
		inline void turn(const rig& r, int root, quat rotation, std::span<anchor> pose) noexcept
		{
			carry(r, root, {pose[root].position, normalize(multiply(rotation, pose[root].rotation))}, pose);
		}
		// Rotation taking one bone direction to another about a shared hinge side.
		inline quat aim(vec from, vec from_pole, vec to, vec to_pole) noexcept
		{
			const auto frame = [](vec direction, vec pole)
			{
				direction = unit(direction);
				pole = sub(pole, scale(direction, dot(pole, direction)));
				if (length(pole) < 1e-3f) pole = cross(direction, std::abs(direction[1]) < .9f ? vec{0, 1, 0} : vec{0, 0, 1});
				pole = unit(pole);
				return from_axis({direction, pole, cross(direction, pole)});
			};
			return normalize(multiply(frame(to, to_pole), conjugate(frame(from, from_pole))));
		}
	}

	// World-space bones. The tracked hands draw their own arms. The body's upper arm
	// follows that arm, so the shoulder has no gap. Its forearm turns back inside the
	// upper arm and its hand goes into the chest, so nobody sees two pairs of hands.
	// This works for every level of detail without replacing any geometry. Without a
	// drawn arm to meet, the whole arm is folded inside the chest.
	inline bool solve(const rig& r, const input& in, const stance& body, const std::array<placed_foot, 2>& feet,
		std::span<anchor> output) noexcept
	{
		if (!r.valid() || output.size() < static_cast<std::size_t>(r.count) || !finite(in.eye) || !std::isfinite(in.yaw) ||
			!std::isfinite(in.floor) || !std::isfinite(in.units_per_meter) || in.units_per_meter <= 0) return false;
		std::array<anchor, 255> pose = r.bind;
		detail::turn(r, r.pelvis, pitch_rotation(r.spine_count ? body.pelvis_pitch : body.chest_pitch), pose);
		for (int i = 0; i < r.spine_count; ++i)
			detail::turn(r, r.spine[i], pitch_rotation((body.chest_pitch - body.pelvis_pitch) / static_cast<float>(r.spine_count)), pose);

		// Solve in a space with the body's heading, below the eye and on the floor.
		const anchor space{{in.eye[0], in.eye[1], in.floor}, yaw_rotation(in.yaw)};
		const auto local = inverse(space);
		const auto shoulders = mix(pose[r.arms[0].root].position, pose[r.arms[1].root].position, .5f);
		auto offset = sub(transform_point(local, body.shoulders), shoulders);
		const float hips = mix(pose[r.legs[0].root].position, pose[r.legs[1].root].position, .5f)[2] + offset[2];
		offset[2] += std::clamp(hips, 4.5f, r.ankle_height + r.leg_length * .985f) - hips;
		for (int i = 0; i < r.count; ++i)
			if (r.below(i, r.pelvis)) pose[i].position = add(pose[i].position, offset); // Leaves a model root on the floor.

		for (unsigned side = 0; side < 2; ++side)
		{
			const auto& leg = r.legs[side];
			const float outward = side ? -1.f : 1.f;
			const auto& f = feet[side];
			const auto hip = pose[leg.root].position;
			const auto standing = add(transform_point(local, f.position), {0, 0, r.ankle_height + f.lift});
			const vec lying{hip[0] - r.leg_length * .985f, hip[1] + outward * 2, r.ankle_height * .9f};
			auto target = mix(standing, lying, body.prone);
			// Between crouch and prone the feet pass beside the hips, not through them.
			target[1] += outward * 15 * std::sin(body.prone * 3.14159265f);
			const float upper = length(sub(pose[leg.middle].position, hip));
			const float lower = length(sub(pose[leg.end].position, pose[leg.middle].position));
			const auto direction = unit(sub(target, hip));
			const float reach = std::clamp(length(sub(target, hip)), std::abs(upper - lower) + 1, (upper + lower) * .998f);
			target = add(hip, scale(direction, reach));
			const float foot_yaw = std::remainder(f.yaw - in.yaw, 6.283185307f) * (1 - body.prone);
			// Knees bend towards the toes, outwards while going down, then to the floor.
			const auto ahead = rotate(yaw_rotation(foot_yaw * .6f), {1, outward * .12f, 0});
			auto pole = sub(scale(ahead, 1 - body.prone), scale(up, body.prone));
			pole[1] += outward * 1.2f * std::sin(body.prone * 3.14159265f);
			auto side_pole = sub(pole, scale(direction, dot(pole, direction)));
			side_pole = length(side_pole) > 1e-3f ? unit(side_pole) : vec{0, 0, 1};
			const float along = (upper * upper - lower * lower + reach * reach) / (2 * reach);
			const float bend = std::sqrt(std::max(0.f, upper * upper - along * along));
			// Without room above the floor the knee swings outwards instead.
			const auto level = cross(direction, up);
			if (const float steep = length(level); bend > .01f && steep > .01f)
			{
				auto aside = scale(level, 1 / steep);
				if (aside[1] * outward < 0) aside = scale(aside, -1);
				const auto rising = unit(sub(up, scale(direction, direction[2])));
				const float lowest = std::clamp((knee_clearance - hip[2] - direction[2] * along) / (bend * steep), -1.f, 1.f);
				if (dot(side_pole, rising) < lowest)
					side_pole = unit(add(scale(rising, lowest), scale(aside, std::sqrt(1 - lowest * lowest))));
			}
			const auto knee = add(hip, add(scale(direction, along), scale(side_pole, bend)));
			const auto facing = rotate(pitch_rotation(r.spine_count ? body.pelvis_pitch : body.chest_pitch), {1, 0, 0});
			detail::turn(r, leg.root, detail::aim(sub(pose[leg.middle].position, hip), facing, sub(knee, hip), side_pole), pose);
			const auto hinge = cross(direction, side_pole);
			detail::turn(r, leg.middle, detail::aim(sub(pose[leg.end].position, pose[leg.middle].position), hinge,
				sub(target, pose[leg.middle].position), hinge), pose);
			const auto sole = multiply(yaw_rotation(foot_yaw), pitch_rotation(mix(f.pitch, 155 * radians, body.prone)));
			detail::carry(r, leg.end, {pose[leg.end].position, normalize(multiply(sole, r.bind[leg.end].rotation))}, pose);
		}

		const auto chest = compose(pose[r.chest], inverse(r.bind[r.chest]));
		const auto fold = [&](int bone, vec direction, vec position)
		{
			const auto rotation = multiply(from_to(direction, {0, 0, -1}), r.bind[bone].rotation);
			detail::carry(r, bone, compose(chest, {position, normalize(rotation)}), pose);
		};
		for (unsigned side = 0; side < 2; ++side)
		{
			const auto& arm = r.arms[side];
			const auto at = [&](int bone) { return r.bind[bone].position; };
			const float y = (side ? -.5f : .5f) * r.shoulder_half_width;
			const vec inside{r.shoulders[0], y, r.shoulders[2] - 2};
			const auto forearm = sub(at(arm.end), at(arm.middle));
			if (joins(in.arms[side], in.units_per_meter))
			{
				const auto joint = pose[arm.root].position;
				const auto elbow = transform_point(local, in.arms[side].elbow);
				// The hands estimate the shoulders from the head alone. Follow them, but
				// never pull the sleeve far out of the torso.
				auto gap = sub(transform_point(local, in.arms[side].shoulder), joint);
				if (const float most = .25f * in.units_per_meter; length(gap) > most) gap = scale(unit(gap), most);
				auto shoulder = add(joint, gap);
				const auto reach = sub(elbow, shoulder);
				const float bone = length(sub(at(arm.middle), at(arm.root)));
				if (length(reach) > 1)
				{
					const auto upper = unit(reach);
					shoulder = sub(shoulder, scale(upper, in.pull[side]));
					const auto swing = from_to(sub(pose[arm.middle].position, joint), upper);
					detail::carry(r, arm.root, {shoulder, normalize(multiply(swing, pose[arm.root].rotation))}, pose);
					const auto now = sub(pose[arm.end].position, pose[arm.middle].position);
					detail::carry(r, arm.middle, {add(shoulder, scale(upper, std::clamp(length(reach), bone * .6f, bone * 1.5f))),
						normalize(multiply(from_to(now, scale(upper, -1)), pose[arm.middle].rotation))}, pose);
					fold(arm.end, forearm, inside);
					continue;
				}
			}
			fold(arm.root, sub(at(arm.middle), at(arm.root)), inside);
			fold(arm.middle, forearm, inside);
			fold(arm.end, forearm, inside);
		}
		// The camera is where the head would be. Only complete character models
		// have head geometry on this bone.
		if (r.head >= 0) fold(r.head, {0, 0, -1}, sub(r.shoulders, {0, 0, 9}));

		for (int i = 0; i < r.count; ++i)
		{
			pose[i] = compose(space, pose[i]);
			if (!finite(pose[i].position)) return false;
		}
		std::copy_n(pose.begin(), r.count, output.begin());
		return true;
	}

	class animator
	{
		gait gait_;
		float floor_{};
		bool valid_{};
	public:
		void reset() noexcept { gait_.reset(); valid_ = false; }
		[[nodiscard]] const gait& steps() const noexcept { return gait_; }
		bool update(const rig& r, input in, std::span<anchor> output) noexcept
		{
			if (!r.valid() || !finite(in.eye) || !std::isfinite(in.floor)) { reset(); return false; }
			// The capsule climbs stairs in jumps.
			if (!valid_ || std::abs(in.floor - floor_) > 30) floor_ = in.floor;
			else floor_ += (in.floor - floor_) * (1 - std::exp(-std::clamp(in.dt, 0.f, .1f) / .06f));
			valid_ = true;
			in.floor = floor_;
			const auto body = make_stance(r, in);
			// Lean moves the hips back; the feet stay under the balance point.
			const vec forward{std::cos(in.yaw), std::sin(in.yaw), 0};
			const float spine = r.shoulders[2] - r.hips[2];
			auto center = sub(body.shoulders, scale(forward, spine * std::sin(body.chest_pitch * .8f) * .5f));
			center[2] = in.floor;
			const float duck = std::clamp(body.chest_pitch / (28 * radians), 0.f, 1.f);
			const auto feet = gait_.update(center, in.yaw, in.grounded, r.foot_spread + duck * 1.5f, in.dt);
			return solve(r, in, body, feet, output);
		}
	};
}
