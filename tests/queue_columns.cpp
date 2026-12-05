#include "../ytdlp-interface/queue_columns.hpp"
#include <cassert>
int main()
{
	using namespace queue_columns;
	assert(less(0, "2", "10", false));
	assert(less(2, "動画2", "動画10", false));
	assert(!less(2, "かな", "カナ", false) && !less(2, "カナ", "かな", false));
	assert(less(3, "9.5%", "10%", false));
	assert(less(4, "59:59", "1:00:00", false));
	assert(less(5, "9+22", "10+22", false));
	assert(less(6, "1280x720", "1080p", false));
	assert(less(8, "900 MB", "~1.2 GB", false));
	assert(less(8, "1,023", "900", true));
	for(unsigned col = 0; col < 12; ++col)
		for(bool reverse : {true,false})
		{
			assert(less(col,"1","---",reverse));
			assert(!less(col,"---","1",reverse));
		}
	assert(upload_date({{"upload_date","20240229"}})=="2024-02-29");
	assert(upload_date({})=="---" && channel({})=="---");
	assert(channel({{"channel","A"},{"uploader","B"}})=="A");
	assert(channel({{"uploader","B"}})=="B");
	assert(now().size()==16);
	for(auto status : {"getting data", "started", "downloading", "processing", "[1/3] 42.5%"})
		assert(color_for_status(status) == status_color::active);
	assert(color_for_status("stopped (42.5%)") == status_color::stopped);
	assert(color_for_status("queued") == status_color::waiting && color_for_status("skip") == status_color::normal);
	assert(color_for_status("done") == status_color::complete && color_for_status("error") == status_color::error);
	assert(waiting_to_download("getting data") && !waiting_to_download("started"));
}
