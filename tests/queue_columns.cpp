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
}
