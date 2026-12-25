#pragma once
#include "queue_text.hpp"

namespace history_preview
{
	using queue_text::decode;
	inline std::string tooltip(const std::wstring &text) { return queue_text::encode_units(text); }

	template<class Measure>
	std::wstring caption(const std::wstring &prefix, const std::wstring &title, const std::wstring &suffix,
		unsigned width, Measure measure)
	{
		auto full = prefix + title + suffix;
		if(!width || measure(full) <= width) return full;
		std::wstring result = prefix;
		for(size_t i = 0; i < title.size();)
		{
			const size_t count = title[i] >= 0xd800 && title[i] <= 0xdbff &&
				i + 1 < title.size() && title[i+1] >= 0xdc00 && title[i+1] <= 0xdfff ? 2 : 1;
			auto next = result + title.substr(i, count);
			if(measure(next + L"\u2026" + suffix) > width) break;
			result = std::move(next);
			i += count;
		}
		return result + L"\u2026" + suffix;
	}
}
