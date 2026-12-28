#pragma once

#include "pose_filter.hpp"
#include <array>
#include <cstdint>

namespace vr::game_view
{
	// Physical head displacement which the native player capsule has taken over.
	//
	// Every command records where the tracked head is, as an absolute world-space
	// offset from the shared tracking origin. PMove then moves the capsule towards
	// that target and stores how much of it is consumed at that command time. The
	// camera, hands and equipment subtract the same amount, so moving the capsule
	// never moves the view. Targets are absolute, not per-frame deltas: native
	// prediction replays each command, and a replay must not walk twice.
	class roomscale_body
	{
	public:
		using vec = pose_filter::vec;
		enum class lane { client, server };
		struct step
		{
			std::uint64_t epoch{};
			vec head{}, consumed{}; // World-axis metres; consumed is always horizontal.
		};
	private:
		struct sample { int time{}; vec value{}; };
		// Holds more commands than prediction can have in flight.
		struct timeline
		{
			std::array<sample, 128> samples{};
			std::size_t next{}, count{};
			void clear() noexcept { next = count = 0; }
			void put(int time, vec value) noexcept
			{
				for (std::size_t i = 0; i < count; ++i)
					if (samples[i].time == time) { samples[i].value = value; return; }
				samples[next] = {time, value};
				next = (next + 1) % samples.size();
				if (count < samples.size()) ++count;
			}
			const sample* latest_through(int time) const noexcept
			{
				const sample* out{};
				for (std::size_t i = 0; i < count; ++i)
					if (samples[i].time <= time && (!out || samples[i].time > out->time)) out = &samples[i];
				return out;
			}
			const sample* first_from(int time) const noexcept
			{
				const sample* out{};
				for (std::size_t i = 0; i < count; ++i)
					if (samples[i].time >= time && (!out || samples[i].time < out->time)) out = &samples[i];
				return out;
			}
		};
		timeline targets_, client_, server_;
		std::uint64_t epoch_{1};
		vec base_{};
		bool started_{};

		vec before(int end_time, lane which) const noexcept
		{
			// Prediction restarts from an authoritative snapshot; prefer its record.
			const auto* prior = server_.latest_through(end_time - 1);
			if (which == lane::client)
				if (const auto* own = client_.latest_through(end_time - 1); own && (!prior || own->time > prior->time))
					prior = own;
			return prior ? prior->value : base_;
		}
		static vec horizontal(vec value) noexcept { return {value[0], value[1], 0}; }
		static bool bounded(vec value) noexcept
		{
			for (float x : value) if (!std::isfinite(x) || std::abs(x) > 100000.f) return false;
			return true;
		}
	public:
		// The epoch survives so an in-flight PMove cannot publish into a new origin.
		void clear() noexcept
		{
			if (!started_) return;
			targets_.clear(); client_.clear(); server_.clear();
			base_ = {}; started_ = false; ++epoch_;
		}
		// Start with the capsule below the head. A player who walked around during
		// a cutscene must not re-enter gameplay metres away from their capsule.
		void begin(vec head, bool following) noexcept
		{
			clear();
			started_ = true;
			base_ = following && bounded(head) ? horizontal(head) : vec{};
		}
		[[nodiscard]] bool started() const noexcept { return started_; }
		void target(int time, vec head) noexcept
		{
			if (started_ && bounded(head)) targets_.put(time, head);
		}
		// A long command can be split, so its substeps share the following target.
		[[nodiscard]] bool prepare(int end_time, lane which, step& output) const noexcept
		{
			if (!started_) return false;
			const auto* wanted = targets_.first_from(end_time);
			if (!wanted) return false;
			output = {epoch_, wanted->value, before(end_time, which)};
			return true;
		}
		// This command moved without following. Replace any value which an earlier
		// prediction of the same command left behind.
		void hold(int end_time, lane which) noexcept
		{
			if (started_) (which == lane::server ? server_ : client_).put(end_time, before(end_time, which));
		}
		bool commit(int end_time, lane which, std::uint64_t epoch, vec consumed) noexcept
		{
			if (!started_ || epoch != epoch_ || !bounded(consumed)) return false;
			(which == lane::server ? server_ : client_).put(end_time, horizontal(consumed));
			return true;
		}
		// Uses the latest known value when movement stops being processed, for
		// example on a ladder or after the option is switched off.
		[[nodiscard]] vec consumed(int time) const noexcept
		{
			if (!started_) return {};
			const auto* own = client_.latest_through(time);
			const auto* server = server_.latest_through(time);
			if (server && (!own || server->time > own->time)) own = server;
			return own ? own->value : base_;
		}
	};
}
