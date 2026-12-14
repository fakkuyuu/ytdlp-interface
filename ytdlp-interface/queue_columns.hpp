#pragma once
#include "json.hpp"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <windows.h>

namespace queue_columns
{
	inline std::string field(const nlohmann::json &info, const char *key)
	{
		auto it = info.find(key);
		return it != info.end() && it->is_string() ? it->get<std::string>() : "";
	}

	inline std::string channel(const nlohmann::json &info)
	{
		auto name = field(info, "channel");
		if(name.empty()) name = field(info, "uploader");
		return name.empty() ? "---" : name;
	}

	inline std::string upload_date(const nlohmann::json &info)
	{
		auto s = field(info, "upload_date");
		if(s.size() != 8 || s.find_first_not_of("0123456789") != s.npos) return "---";
		return s.substr(0,4) + "-" + s.substr(4,2) + "-" + s.substr(6);
	}

	inline std::string now()
	{
		SYSTEMTIME t;
		GetLocalTime(&t);
		char buf[32];
		std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u", unsigned(t.wYear), unsigned(t.wMonth),
			unsigned(t.wDay), unsigned(t.wHour), unsigned(t.wMinute));
		return buf;
	}

	inline std::wstring wide(std::string_view s)
	{
		int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
		std::wstring out(n, L'\0');
		if(n) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
		return out;
	}

	inline int natural(const std::string &a, const std::string &b)
	{
		auto x = wide(a), y = wide(b);
		int result = CompareStringEx(L"ja-JP", NORM_IGNORECASE | NORM_IGNOREWIDTH | NORM_IGNOREKANATYPE | SORT_DIGITSASNUMBERS,
			x.c_str(), -1, y.c_str(), -1, nullptr, nullptr, 0);
		return result ? result - CSTR_EQUAL : a.compare(b);
	}

	inline std::optional<double> number(std::string_view &s)
	{
		double value{};
		auto result = std::from_chars(s.data(), s.data()+s.size(), value);
		if(result.ec != std::errc{}) return {};
		s.remove_prefix(result.ptr-s.data());
		return value;
	}

	enum class status_color { waiting, active, complete, error, stopped, normal };

	inline status_color color_for_status(std::string_view text)
	{
		if(text == "queued") return status_color::waiting;
		if(text == "done") return status_color::complete;
		if(text == "error") return status_color::error;
		if(text.starts_with("stopped")) return status_color::stopped;
		if(text == "getting data" || text == "started" || text == "downloading" ||
			text == "processing" || text.find('%') != text.npos)
			return status_color::active;
		return status_color::normal;
	}

	inline bool waiting_to_download(std::string_view text)
	{
		return text == "queued" || text == "getting data";
	}

	inline std::optional<double> magnitude(size_t col, std::string_view s)
	{
		if(col == 3)
		{
			if(s == "queued") return 0;
			if(s == "getting data") return 50;
			if(s == "started" || s == "processing" || s.starts_with("downloading")) return 100;
			if(s.find('%') != s.npos)
			{
				auto end = s.find('%'), start = s.find_last_not_of("0123456789.", end-1);
				auto digits = s.substr(start == s.npos ? 0 : start+1);
				return 100 + number(digits).value_or(0);
			}
			if(s == "done") return 300;
			if(s == "skip") return 400;
			if(s == "error") return 500;
			if(s.starts_with("stopped")) return 600;
			return 700;
		}
		if(col == 8 && s.starts_with("~")) s.remove_prefix(1);
		auto n = number(s);
		if(!n) return {};
		if(col == 4)
		{
			while(s.starts_with(":"))
			{
				s.remove_prefix(1);
				auto part = number(s);
				if(!part) return {};
				*n = *n * 60 + *part;
			}
		}
		if(col == 6 && s.starts_with("x"))
		{
			s.remove_prefix(1);
			return number(s);
		}
		if(col == 8)
		{
			while(s.starts_with(" ")) s.remove_prefix(1);
			if(s.starts_with("K")) *n *= 1024.;
			if(s.starts_with("M")) *n *= 1048576.;
			if(s.starts_with("G")) *n *= 1073741824.;
			if(s.starts_with("T")) *n *= 1099511627776.;
		}
		return n;
	}

	inline bool less(size_t col, const std::string &a, const std::string &b, bool reverse)
	{
		auto missing = [](const std::string &s) { return s.empty() || s == "---" || s == "..." || s == " "; };
		if(missing(a) || missing(b)) return !missing(a) && missing(b);
		if(col == 0 || col == 3 || col == 4 || col == 6 || col == 8)
		{
			auto numeric_key = [col](const std::string &text)
			{
				if(col != 8 || text.find(',') == text.npos) return magnitude(col, text);
				auto normalized = text;
				std::erase(normalized, ',');
				return magnitude(col, normalized);
			};
			auto x = numeric_key(a), y = numeric_key(b);
			if(x.has_value() != y.has_value()) return x.has_value();
			if(x && *x != *y) return reverse ? *x > *y : *x < *y;
		}
		int order = natural(a,b);
		return reverse ? order > 0 : order < 0;
	}
}
