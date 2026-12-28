#include <nana/gui/widgets/form.hpp>
#include <nana/gui/widgets/listbox.hpp>
#include <windows.h>
#include <iostream>


#include "../ytdlp-interface/format_selection.hpp"
#include <cassert>
#include <memory>
#include <stdexcept>

inline void test_format_preview()
{
	using namespace std::chrono_literals;
	std::promise<void> release;
	auto gate = release.get_future().share();
	auto finished = std::make_shared<std::promise<void>>();
	auto done = finished->get_future();
	{
		auto first = format_selection::fetch_thumbnail("old", [gate, finished](std::string url) {
			assert(gate.wait_for(10s) == std::future_status::ready);
			finished->set_value_at_thread_exit();
			return url;
		});
		// Closing this dialog must not wait for its request.
	}
	auto next = format_selection::fetch_thumbnail("new", [](std::string url) { return url; });
	release.set_value();
	assert(done.wait_for(10s) == std::future_status::ready);
	assert(next.get() == "new");
	auto failure = format_selection::fetch_thumbnail("missing", [](std::string) -> std::string {
		throw std::runtime_error("offline");
	});
	try { (void)failure.get(); assert(false); }
	catch(const std::runtime_error &e) { assert(std::string(e.what()) == "offline"); }
}

static void formats_dialog(bool hide, bool video, std::vector<int> &saved)
{
	nana::form fm{nana::rectangle{20, 20, 700, 260}};
	nana::listbox formats{fm, nana::rectangle{0, 0, 680, 240}};
	formats.checkable(true);
	for(auto col : {"format", "acodec", "vcodec", "ext", "fps", "ch", "vbr", "abr", "tbr", "asr", "filesize"})
		formats.append_header(col, 55);
	formats.append({"Audio only", "Video only"});
	for(auto fmt : {"91", "92", "93", "94", "300", "301"})
		formats.at(0).append({fmt, "aac", "avc", "mp4", "30", "---", "---", "---", "900", "---", "---"});
	if(hide)
		for(auto id : {5, 6, 7, 9, 10}) formats.column_at(id).visible(false);
	if(!video) formats.erase(2);
	formats.erase(1);
	if(video)
	{
		formats.at(1).append({"v1"});
		formats.at(1).append({"v2"});
	}
	format_selection::restore_columns(formats, saved);
	const std::vector<int> layout {2, 0, 1, 3, 8, 5, 6, 7, 4, 9, 10};
	{
		if(saved.empty())
		{
			formats.move_column(1, 0);
			formats.move_column(2, 1);
			formats.move_column(8, 4);
			formats.move_column(4, 8);
		}
		else assert(format_selection::column_order(formats) == layout);
		auto invalid = layout;
		invalid.back() = 2;
		format_selection::restore_columns(formats, invalid);
		assert(format_selection::column_order(formats) == layout);
		assert(!format_selection::audio_header(formats, nana::listbox::index_pair{}));
		formats.at(0).at(0).check(true);
		auto last = formats.at(0).back();
		last.check(true);
		format_selection::choose(formats, last, true);
		assert(formats.checked().size() == 1 && last.checked());
		if(video)
		{
			formats.at(1).at(0).check(true);
			auto v = formats.at(1).back();
			v.check(true);
			format_selection::choose(formats, v, false);
			assert(formats.checked().size() == 1 && v.checked());
		}
	}
	bool closed = false;
	fm.events().unload([&] {
		saved = format_selection::column_order(formats);
		closed = true;
	});
	fm.show();
	SendMessageW(reinterpret_cast<HWND>(fm.native_handle()), WM_CLOSE, 0, 0);
	assert(closed && saved == layout);
}

int main()
{
	test_format_preview();
	std::vector<int> order;
	for(int i = 0; i < 12; ++i)
		formats_dialog(i % 3 != 2, i % 3 == 1, order);
	std::cout << "12 WM_CLOSE and reorder cycles, group selection and late thumbnail OK" << std::endl;
}
