//// By Fanxiushu 2016-10-04
/////
#pragma once

#include <chrono>

struct frame_t
{
	unsigned char* buffer;
	int   length;
	// int   data_length;
	int   width;
	int   height;
	int   delay_msec; ///停留时间
	std::chrono::time_point<std::chrono::high_resolution_clock> last_frame_time;
	////
	void* param;  ///
};

typedef int (*FRAME_CALLBACK)(frame_t* frame);

struct uvc_vcam_t
{
	int pid;
	int vid;
	const char* manu_fact;
	const char* product; 
	FRAME_CALLBACK frame_callback; ///
	void* param; 
};

//// function
void* vcam_create(uvc_vcam_t* uvc, int width, int height);

void vcam_destroy(void* handle);

