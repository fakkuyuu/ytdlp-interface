#include "../ytdlp-interface/queue_status_cell.hpp"
#include <nana/gui/widgets/form.hpp>
#include <nana/paint/pixel_buffer.hpp>
#include <cassert>
#include <set>

int main()
{
	nana::form form{nana::rectangle{20, 20, 360, 140}};
	nana::listbox list{form, nana::rectangle{0, 0, 350, 130}};
	list.append_header("Title", 140);
	list.append_header("Status", 160);
	list.at(0).append({"Example", ""});
	auto row = list.at(0).back();
	form.show();

	for(bool dark : {true, false})
	{
		queue_appearance::settings options;
		auto &palette = options.colors(dark);
		palette[0] = 0xff60f8;
		nlohmann::json saved = options;
		auto loaded = nlohmann::json::parse(saved.dump()).get<queue_appearance::settings>();
		assert(loaded.colors(dark) == palette && loaded.alternate_rows);
		assert(queue_columns::status_cell("queued", palette).custom_format->fgcolor == nana::colors::black);
		assert(queue_columns::status_cell("queued", palette).custom_format->bgcolor == nana::color{static_cast<nana::color_rgb>(0xff60f8)});
		std::set<unsigned> distinct;
		for(const char *status : {"queued", "getting data", "done", "error", "stopped"})
		{
			auto cell = queue_columns::status_cell(status, palette);
			assert(cell.custom_format);
			auto rgb = cell.custom_format->bgcolor.px_color().value & 0xffffff;
			assert(distinct.insert(rgb).second);
			row.text(1, std::move(cell));
			nana::API::refresh_window(list);
			nana::paint::graphics graph;
			assert(nana::API::window_graphics(list, graph));
			nana::paint::pixel_buffer pixels;
			assert(pixels.open(graph.handle()));
			unsigned matches = 0;
			for(unsigned y = 0; y < pixels.size().height; ++y)
				for(unsigned x = 0; x < pixels.size().width; ++x)
					if((pixels[y][x].value & 0xffffff) == rgb)
					{
						assert(x >= 140);
						++matches;
					}
			assert(matches > 100);
		}
		assert(!queue_columns::status_cell("skip", palette).custom_format);
	}

	list.at(0).append({"Alpha", ""});
	list.at(0).append({"Zulu", ""});
	nana::color normal{nana::colors::white}, text{nana::colors::black};
	queue_appearance::settings options;
	options.light[queue_appearance::stripe] = 0x8be5db;
	auto stripe = queue_columns::alternate_background(options.light, normal, text);
	auto paint_rows = [&] {
		queue_columns::for_each_display_row(list, [&](auto item, size_t pos) {
			item.bgcolor(options.alternate_rows && pos % 2 ? stripe : normal);
		});
	};
	paint_rows();
	assert(list.at(0).at(1).bgcolor() == stripe);
	list.sort_col(0);
	paint_rows();
	assert(row.bgcolor() == stripe && list.at(0).at(1).bgcolor() == normal);
	list.erase(list.at(0).at(1));
	paint_rows();
	assert(row.bgcolor() == normal && list.at(0).back().bgcolor() == stripe);
	options.alternate_rows = false;
	paint_rows();
	assert(list.at(0).back().bgcolor() == normal);
	auto saved = nlohmann::json(options);
	assert(!nlohmann::json::parse(saved.dump()).get<queue_appearance::settings>().alternate_rows);
}
