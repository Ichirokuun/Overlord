#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

// Shadow-only objects: removed from the eyes after native visibility, while the
// shadow views keep them. MWR's scene records and visibility bytes are known;
// H2 has the same preparation function. Its table addresses are read from that
// code and used only once a visible object of ours was found in them.
namespace scene_models::dobj_visibility
{
	// One visibility byte per record follows the records; the first group is the eyes'.
	inline constexpr std::size_t capacity = 512, stride = 0xb0, object_offset = 0x98;
	inline constexpr std::size_t records_size = capacity * stride, table_size = records_size + capacity;

	inline const void* object(const std::byte* records, std::size_t index) noexcept
	{
		const void* out{};
		std::memcpy(&out, records + index * stride + object_offset, sizeof(out));
		return out;
	}

	// Data addresses named by x64 instructions: relative to the instruction or,
	// for indexed access, to the image. Other bytes can look alike, so a result
	// is only a hint.
	inline std::vector<std::uintptr_t> referenced_data(std::span<const std::uint8_t> code, std::uintptr_t address,
		std::uintptr_t image, std::uintptr_t begin, std::uintptr_t end)
	{
		std::vector<std::uintptr_t> out;
		for (std::size_t i = 2; i + 4 <= code.size(); ++i)
		{
			std::int32_t displacement{};
			std::memcpy(&displacement, code.data() + i, 4);
			const auto direct = code[i - 1], indexed = code[i - 2];
			std::uintptr_t target{};
			if ((direct & 0xc7) == 0x05) target = address + i + 4 + static_cast<std::intptr_t>(displacement);
			else if (((direct & 0xc0) == 0x80 && (direct & 7) != 4) || (indexed & 0xc7) == 0x84) target = image + static_cast<std::intptr_t>(displacement);
			if (target >= begin && target < end) out.push_back(target);
		}
		std::sort(out.begin(), out.end());
		out.erase(std::unique(out.begin(), out.end()), out.end());
		return out;
	}
	// Record tables whose visibility bytes the preparation code also names. Its
	// record reference may point at any field of the first record.
	inline std::vector<std::uintptr_t> table_candidates(std::span<const std::uintptr_t> preparation, std::span<const std::uintptr_t> insertion)
	{
		std::vector<std::uintptr_t> out;
		for (const auto visibility : preparation)
		{
			if (visibility < records_size) continue;
			const auto records = visibility - records_size;
			const auto named = [&](std::span<const std::uintptr_t> all)
			{ return std::any_of(all.begin(), all.end(), [&](std::uintptr_t at) { return at >= records && at < records + stride; }); };
			if (!(records % 8) && (named(preparation) || named(insertion)) && out.size() < 32) out.push_back(records);
		}
		return out;
	}

	enum class evidence { none, listed, visible };
	// `table` is a copy of records and visibility bytes.
	template <class Owned>
	evidence inspect(std::span<const std::byte> table, Owned owned)
	{
		if (table.size() != table_size) return evidence::none;
		const auto visibility = table.subspan(records_size);
		if (std::any_of(visibility.begin(), visibility.end(), [](std::byte v) { return std::to_integer<unsigned>(v) > 3; })) return evidence::none;
		auto out = evidence::none;
		for (std::size_t i = 0; i < capacity; ++i)
			if (const auto* o = object(table.data(), i); o && owned(o))
			{
				if (visibility[i] == std::byte{1}) return evidence::visible;
				out = evidence::listed;
			}
		return out;
	}
	// Older records past the current count may be cleared too; nothing reads them.
	template <class Select>
	void hide(std::byte* table, Select select)
	{
		for (std::size_t i = 0; i < capacity; ++i)
			if (const auto* o = object(table, i); o && select(o)) table[records_size + i] = std::byte{0};
	}
}
