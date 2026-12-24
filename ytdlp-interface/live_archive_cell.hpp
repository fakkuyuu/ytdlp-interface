#pragma once

#include "live_archive.hpp"
#include "queue_status_cell.hpp"

namespace live_watch
{
	inline nana::listbox::cell archive_cell(const archive_info &info, bool checking,
		const queue_appearance::palette &palette, bool dark)
	{
		using cell = nana::listbox::cell;
		using color = queue_columns::status_color;
		const auto tone = checking ? archive_tone::active : info.tone();
		auto text = checking ? std::string("Checking...") : info.label();
		auto from_queue = [&](color index) { return palette.at(static_cast<size_t>(index)); };
		unsigned rgb;
		switch(tone)
		{
		case archive_tone::ready: rgb = from_queue(color::complete); break;
		case archive_tone::active: rgb = from_queue(color::active); break;
		case archive_tone::waiting: rgb = from_queue(color::waiting); break;
		case archive_tone::members: rgb = from_queue(color::stopped); break;
		case archive_tone::removed: rgb = from_queue(color::error); break;
		case archive_tone::hidden: rgb = dark ? 0x63488c : 0xdecaff; break;
		case archive_tone::unknown: rgb = dark ? 0x505762 : 0xe0e4ea; break;
		default: return cell{std::move(text)};
		}
		nana::color bg{static_cast<nana::color_rgb>(rgb)};
		return cell{std::move(text), {bg, queue_columns::readable_text(bg)}};
	}
}
