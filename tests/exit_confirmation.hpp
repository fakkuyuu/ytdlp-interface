#pragma once

#include "../ytdlp-interface/exit_confirmation.hpp"
#include <cassert>
#include <iostream>
#include <thread>

inline void test_exit_confirmation()
{
	using namespace exit_confirmation;
	std::atomic_size_t active {0};
	prompt confirm;
	unsigned calls = 0;
	std::wstring message;
	bool answer = false;
	auto ask = [&](const std::wstring &text) {
		++calls;
		message = text;
		return answer;
	};

	// Queued items, metadata scans and idle channel watches do not own downloads.
	assert(confirm.allow({active.load(), 0}, ask) && calls == 0);
	{
		download processing(active);
		assert(!confirm.allow({active.load(), 0}, ask));
		assert(calls == 1 && message.find(L"Active downloads: 1") != std::wstring::npos);
		assert(message.find(L"Live recordings") == std::wstring::npos);
		download next(active);
		assert(!confirm.allow({active.load(), 3}, ask));
		assert(calls == 2 && active == 2);
		assert(message.find(L"Active downloads: 2") != std::wstring::npos);
		assert(message.find(L"Live recordings: 3") != std::wstring::npos);
		// Launch, cancellation and early returns must release each credit once.
		std::thread worker([job = std::move(next)]() mutable { job.finish(); });
		worker.join();
		assert(active == 1);
		std::thread stopped([job = std::move(processing)] {});
		stopped.join();
		assert(active == 0);
	}
	assert(confirm.allow({active.load(), 0}, ask) && calls == 2);
	assert(!confirm.allow({0, 1}, ask) && calls == 3);
	assert(message.find(L"Active downloads") == std::wstring::npos);
	assert(!confirm.allow({1, 1}, [&](const std::wstring &) {
		assert(!confirm.allow({0, 0}, ask) && !confirm.allow({1, 1}, ask));
		return false;
	}));
	assert(calls == 3);
	// An additional save-failure warning is cancellable even when idle.
	assert(!confirm.confirm([&] {
		assert(!confirm.allow({0, 0}, ask));
		assert(!confirm.confirm([] { return true; }));
		return false;
	}));
	assert(confirm.allow({0, 0}, ask) && calls == 3);
	answer = true;
	assert(confirm.allow({1, 1}, ask) && calls == 4);
	assert(confirm.allow({1, 0}, ask) && calls == 5);
	assert(confirm.allow({0, 1}, ask) && calls == 6);
	std::cout << "Exit confirmation: idle, queue, Watch, combined, cancellation and re-entry passed\n";
}
