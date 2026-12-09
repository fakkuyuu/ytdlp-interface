#pragma once

#include <nana/gui/widgets/listbox.hpp>
#include "queue_columns.hpp"
#include "queue_appearance.hpp"
#include <cmath>

namespace queue_columns
{
	// Nana repaints the entire list each time a cell is assigned.
	template<class Line, class SetCell>
	void apply_line(nana::listbox &list, bool drawing_enabled, Line &line, SetCell set_cell)
	{
		auto update = [&] {
			for(size_t n = 0; n < line.size(); ++n)
				if(!line[n].empty()) set_cell(n + 1, std::move(line[n]));
		};
		if(drawing_enabled && std::count_if(line.begin(), line.end(), [](const auto &s) { return !s.empty(); }) > 1)
			list.avoid_drawing(update);
		else update();
	}

	inline nana::color readable_text(nana::color bg)
	{
		auto linear = [](double channel) {
			double s = channel / 255.;
			return s <= .04045 ? s / 12.92 : std::pow((s + .055) / 1.055, 2.4);
		};
		double luminance = .2126 * linear(bg.r()) + .7152 * linear(bg.g()) + .0722 * linear(bg.b());
		return luminance > .179 ? nana::colors::black : nana::colors::white;
	}

	inline nana::listbox::cell status_cell(std::string text, const queue_appearance::palette &palette)
	{
		using cell = nana::listbox::cell;
		auto status = color_for_status(text);
		if(status == status_color::normal) return cell{std::move(text)};
		auto rgb = palette.at(static_cast<size_t>(status));
		nana::color bg{static_cast<nana::color_rgb>(rgb)};
		return cell{std::move(text), {bg, readable_text(bg)}};
	}

	inline nana::color alternate_background(const queue_appearance::palette &palette,
		nana::color background, nana::color foreground)
	{
		auto rgb = palette[queue_appearance::stripe];
		return rgb == queue_appearance::automatic ? background.blend(foreground, .095) :
			nana::color{static_cast<nana::color_rgb>(rgb)};
	}

	template<typename Visitor>
	void for_each_display_row(nana::listbox &list, Visitor visit)
	{
		for(size_t c = 0; c < list.size_categ(); ++c)
		{
			auto category = list.at(c);
			for(size_t pos = 0; pos < category.size(); ++pos)
				visit(category.at(category.index_cast(pos, true)), pos);
		}
	}
}
