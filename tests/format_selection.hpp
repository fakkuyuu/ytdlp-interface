#pragma once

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
