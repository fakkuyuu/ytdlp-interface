#pragma once

#include <windows.h>
#include <codecvt>
#include <locale>
#include <string>
#include <string_view>

namespace history_preview
{
	// New metadata is UTF-8. Older queue cells can contain the two UTF-16
	// surrogates of a non-BMP character encoded separately for Nana.
	inline std::wstring decode(std::string_view bytes)
	{
		std::wstring result;
		auto append_utf8 = [&](std::string_view span) {
			if(span.empty()) return;
			const int length = static_cast<int>(span.size());
			const int count = MultiByteToWideChar(CP_UTF8, 0, span.data(), length, nullptr, 0);
			const auto offset = result.size();
			result.resize(offset + count);
			MultiByteToWideChar(CP_UTF8, 0, span.data(), length, result.data() + offset, count);
		};
		size_t start = 0;
		for(size_t i = 0; i + 6 <= bytes.size(); ++i)
		{
			auto p = reinterpret_cast<const unsigned char *>(bytes.data() + i);
			if(p[0] != 0xed || (p[1] & 0xf0) != 0xa0 || (p[2] & 0xc0) != 0x80 ||
				p[3] != 0xed || (p[4] & 0xf0) != 0xb0 || (p[5] & 0xc0) != 0x80) continue;
			append_utf8(bytes.substr(start, i - start));
			result.push_back(static_cast<wchar_t>(0xd800 + ((p[1] & 15) << 6) + (p[2] & 63)));
			result.push_back(static_cast<wchar_t>(0xdc00 + ((p[4] & 15) << 6) + (p[5] & 63)));
			i += 5;
			start = i + 1;
		}
		append_utf8(bytes.substr(start));
		return result;
	}

	// The bundled Nana tooltip takes bytes and decodes each UTF-16 unit separately.
	inline std::string tooltip(const std::wstring &text)
	{
		return std::wstring_convert<std::codecvt_utf8<wchar_t>>{}.to_bytes(text);
	}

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
