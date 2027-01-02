#pragma once

#include <string_view>

namespace url_input
{
	constexpr bool contains_whitespace(std::wstring_view value) noexcept
	{
		for(const wchar_t ch : value)
		{
			if(ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n' ||
				ch == L'\v' || ch == L'\f' || ch == L'\u00a0' || ch == L'\u3000')
				return true;
		}
		return false;
	}

	constexpr bool should_reject(std::wstring_view value, bool is_local_file) noexcept
	{
		return !value.empty() && !is_local_file && contains_whitespace(value);
	}
}
