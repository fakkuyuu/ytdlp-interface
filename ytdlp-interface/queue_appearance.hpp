#pragma once

#include "json.hpp"
#include <array>
#include <string_view>

namespace queue_appearance
{
	using palette = std::array<unsigned, 6>;
	constexpr unsigned automatic = 0x1000000;
	constexpr palette dark_defaults {0x68591a, 0x185785, 0x21633c, 0x842d39, 0x834514, automatic};
	constexpr palette light_defaults {0xffeb99, 0xa5d9ff, 0xabe8ba, 0xffb8bc, 0xffc395, automatic};
	constexpr size_t stripe = 5;
	constexpr std::array<const char *, 6> keys {"queued", "active", "done", "error", "stopped", "alternate_row"};

	struct settings
	{
		bool alternate_rows = true;
		palette dark = dark_defaults, light = light_defaults;
		palette &colors(bool is_dark) { return is_dark ? dark : light; }
	};

	inline void to_json(nlohmann::json &j, const settings &s)
	{
		j = {{"alternate_rows", s.alternate_rows}};
		for(size_t i = 0; i < keys.size(); ++i)
		{
			j["dark"][keys[i]] = s.dark[i];
			j["light"][keys[i]] = s.light[i];
		}
	}

	inline void from_json(const nlohmann::json &j, settings &s)
	{
		if(!j.is_object()) return;
		if(j.contains("alternate_rows") && j["alternate_rows"].is_boolean())
			s.alternate_rows = j["alternate_rows"].get<bool>();
		for(bool dark : {false, true})
		{
			auto mode = j.find(dark ? "dark" : "light");
			if(mode == j.end() || !mode->is_object()) continue;
			for(size_t i = 0; i < keys.size(); ++i)
			{
				auto value = mode->find(keys[i]);
				if(value == mode->end() || !value->is_number_unsigned()) continue;
				auto rgb = value->get<std::uint64_t>();
				if(rgb < automatic || (i == stripe && rgb == automatic))
					s.colors(dark)[i] = static_cast<unsigned>(rgb);
			}
		}
	}
}
