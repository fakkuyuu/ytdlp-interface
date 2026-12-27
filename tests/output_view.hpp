#pragma once
#include "../ytdlp-interface/output_view.hpp"
#include <cassert>
#include <iostream>

inline void test_output_view()
{
	using namespace output_view;
	std::string buf, control;
	cache view;
	unsigned replaced = 0, extended = 0;
	auto sync = [&](bool full = false) {
		auto op = view.sync(buf, full, [&](std::string_view s) { control = s; ++replaced; },
			[&](std::string_view s) { control.append(s); ++extended; });
		assert(control == view.shown && control == std::string_view(buf).substr(view.offset));
		return op;
	};
	assert(sync() == edit::none);
	buf = "[GUI] initial\n";
	assert(sync() == edit::replace);
	for(int i = 0; i < 50; ++i) assert(sync() == edit::none);
	const auto greeting = std::string("\xe3\x81\x82\xf0\x9f\x99\x8c");
	for(int i = 0; i < 30; ++i) append(buf, greeting, 0);
	assert(sync() == edit::extend && extended == 1 && replaced == 1);
	buf = "other row";
	view.reset();
	assert(sync() == edit::replace);
	buf.clear();
	assert(sync() == edit::replace && control.empty());

	// A large, unlimited buffer should never be fully laid out on a normal switch.
	while(buf.size() < 4*1024*1024) append(buf, greeting, 0);
	const auto bytes = buf.size();
	assert(sync() == edit::replace && control.size() <= cache::max_view && view.offset > 0);
	assert((static_cast<unsigned char>(control.front()) & 0xc0) != 0x80);
	for(int i = 0; i < 100; ++i) assert(sync() == edit::none);
	assert(sync(true) == edit::replace && control.size() == bytes);
	assert(sync(false) == edit::replace && control.size() <= cache::max_view);
	assert(buf.size() == bytes);
	view.reset();
	buf.clear();
	for(int i = 0; i < 10000; ++i)
	{
		view.trimmed(append(buf, greeting + "\n", 30000));
		if(i % 10 == 0) sync();
		assert(buf.size() <= 30000 && (static_cast<unsigned char>(buf.front()) & 0xc0) != 0x80);
	}
	sync();
	assert(replaced < 20 && extended > 950);
	assert(control.ends_with(greeting + "\n"));
	view.trimmed(append(buf, greeting, 4));
	assert(sync() == edit::replace && control == "\xf0\x9f\x99\x8c");
	std::cout << "Output view: large log, unchanged switches, UTF-8, rolling buffer, append and full view OK\n";
}
