#pragma once

#include <nana/gui/widgets/listbox.hpp>
#include "queue_columns.hpp"

namespace queue_columns
{
	inline nana::listbox::cell status_cell(std::string text, bool dark)
	{
		using cell = nana::listbox::cell;
		const char *background;
		switch(color_for_status(text))
		{
		case status_color::waiting:  background = dark ? "#68591a" : "#ffeb99"; break;
		case status_color::active:   background = dark ? "#185785" : "#a5d9ff"; break;
		case status_color::complete: background = dark ? "#21633c" : "#abe8ba"; break;
		case status_color::error:    background = dark ? "#842d39" : "#ffb8bc"; break;
		case status_color::stopped:  background = dark ? "#834514" : "#ffc395"; break;
		default: return cell{std::move(text)};
		}
		return cell{std::move(text), {nana::color{background},
			dark ? nana::colors::white : nana::colors::black}};
	}
}
