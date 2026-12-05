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
		std::set<unsigned> distinct;
		for(const char *status : {"queued", "getting data", "done", "error", "stopped"})
		{
			auto cell = queue_columns::status_cell(status, dark);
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
		assert(!queue_columns::status_cell("skip", dark).custom_format);
	}
}
