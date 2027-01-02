#pragma once
#include <atomic>
#ifdef _WIN32
#include <thread>
#include <windows.h>
#endif

namespace queue_download
{
	class stop_state
	{
		std::atomic_bool requested_ {false};
	public:
		bool request() noexcept { return !requested_.exchange(true); }
		bool requested() const noexcept { return requested_.load(); }
		void reset() noexcept { requested_ = false; }
	};

	// A slow postprocessor can free one slot but still owns its queue row.
	struct slot
	{
		std::atomic_bool released {false};
		bool release(bool started, bool automatic_add, bool collection)
		{
			return started && !automatic_add && !collection && !released.exchange(true);
		}
	};

#ifdef _WIN32
	// A worker may send synchronous UI messages. Only join a finished thread
	// here, never detach a live download to make room for another one.
	inline bool reap(std::thread &worker)
	{
		if(!worker.joinable()) return true;
		if(WaitForSingleObject(worker.native_handle(), 0) != WAIT_OBJECT_0) return false;
		worker.join();
		return true;
	}
#endif
}
