//////Fanxiushu 2016-10-06

#include <Windows.h>
#include <stdio.h>
#include <iostream>
#include <thread>
#include <vector>
#include <mutex>
#include <string>
#include "uvc_vcam.h"

extern "C" {
	#include <libavformat/avformat.h>
	#include <libavcodec/avcodec.h>
	#include <libswscale/swscale.h>
	#include <libavutil/imgutils.h>
	#include <libavutil/log.h>
	#include <libavutil/error.h>
}

struct VideoParam
{
	AVFormatContext* formatContext;
	AVCodecContext* codecContext;
	AVCodecParameters* codecParameters;
	int videoStreamIndex;

	VideoParam() : formatContext(nullptr), codecContext(nullptr), codecParameters(nullptr), videoStreamIndex(-1) {}
};

struct LockedFrame
{
	static const int SIZE = 10000000;

	std::mutex mutex;

	unsigned char* buffer;
	int   length;
	int   width;
	int   height;

	LockedFrame() : length(0), width(0), height(0) {
		buffer = (unsigned char*)malloc(SIZE);
	}

	~LockedFrame() { free(buffer); }
};

int frame_callback(frame_t* frame)
{
	LockedFrame* locked_frame = (LockedFrame*)frame->param;
	
	std::unique_lock<std::mutex> _lock(locked_frame->mutex);

	if (frame->length != locked_frame->length) {
		std::cerr << "Error inconsistent frame length, expect: " << frame->length << ", actual: " << locked_frame->length << std::endl;
		return -1;
	}
	if (frame->width != locked_frame->width) {
		std::cerr << "Error inconsistent frame width, expect: " << frame->width << ", actual: " << locked_frame->width << std::endl;
		return -1;
	}
	if (frame->height != locked_frame->height) {
		std::cerr << "Error inconsistent frame height, expect: " << frame->height << ", actual: " << locked_frame->height << std::endl;
		return -1;
	}

	memcpy(frame->buffer, locked_frame->buffer, frame->length);

	frame->delay_msec = 0;
	frame->last_frame_time = std::chrono::high_resolution_clock::now();

	return 0;
}

int udp_server_init(VideoParam* videoParam, std::string port, int width, int height)
{
	avformat_network_init();

	av_log_set_level(AV_LOG_ERROR);

	// �1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7
	const AVInputFormat* format = av_find_input_format("rawvideo");
	if (!format) {
		std::cerr << "Failed to find input format" << std::endl;
		return 0;
	}

	AVDictionary* format_opts = NULL;
	std::string video_size = std::to_string(width) + "x" + std::to_string(height);
	av_dict_set(&format_opts, "video_size", video_size.c_str(), 0);
	av_dict_set(&format_opts, "pixel_format", "yuyv422", 0);
	av_dict_set(&format_opts, "overrun_nonfatal", "1", 0);
	av_dict_set(&format_opts, "max_delay", 0, 0);
	av_dict_set(&format_opts, "buffer_size", "1073741824", 0);
	av_dict_set(&format_opts, "fifo_size", "100000000", 0);

	std::string udp_address = "udp://127.0.0.1:";
	udp_address += port;

	// �1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7
	int ret = avformat_open_input(&videoParam->formatContext, udp_address.c_str(), format, &format_opts);
	if (ret != 0) {
		char errorBuffer[AV_ERROR_MAX_STRING_SIZE];
		av_strerror(ret, errorBuffer, AV_ERROR_MAX_STRING_SIZE);
		std::cerr << "Failed to open input stream: " << errorBuffer << std::endl;
		return -1;
	}

	// �1�7�1�7�0�0�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�0�4
	if (avformat_find_stream_info(videoParam->formatContext, nullptr) < 0) {
		// �1�7�1�7�1�7�1�7�1�7�1�7�0�0�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�0�4�0�2�1�7�1�9�1�7�1�7�1�7�1�7
		std::cerr << "Failed to read input stream info" << std::endl;
		return -1;
	}

	// �0�0�1�7�1�7�1�7�1�7�0�1�1�7�1�7�1�7�1�7�1�7�1�7
	videoParam->videoStreamIndex = -1;
	for (unsigned int i = 0; i < videoParam->formatContext->nb_streams; i++) {
		if (videoParam->formatContext->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
			videoParam->videoStreamIndex = i;
			break;
		}
	}

	if (videoParam->videoStreamIndex == -1) {
		// �1�7�1�7�1�7�1�7�Ą1�7�0�9�1�7�1�7�1�7�0�1�1�7�1�7�1�7�1�7�1�7�1�7�1�7
		std::cerr << "Failed to find input stream" << std::endl;
		return -1;
	}

	// �1�7�1�7�0�3�1�7�1�7�1�7�1�7�0�1�1�7�1�7�1�7�1�7�1�7�1�7
	videoParam->codecParameters = videoParam->formatContext->streams[videoParam->videoStreamIndex]->codecpar;
	videoParam->codecParameters->codec_id = AV_CODEC_ID_RAWVIDEO;
	videoParam->codecParameters->format = AV_PIX_FMT_YUYV422;
	videoParam->codecParameters->width = width;
	videoParam->codecParameters->height = height;

	const AVCodec* codec = avcodec_find_decoder(videoParam->codecParameters->codec_id);
	if (!codec) {
		std::cerr << "Failed to find decoder" << std::endl;
		return -1;
	}

	videoParam->codecContext = avcodec_alloc_context3(codec);
	if (!videoParam->codecContext) {
		std::cerr << "Failed to alloc decoder context" << std::endl;
		return -1;
	}

	if (avcodec_parameters_to_context(videoParam->codecContext, videoParam->codecParameters) < 0) {
		std::cerr << "Failed to convert parameters to context" << std::endl;
		return -1;
	}

	if (avcodec_open2(videoParam->codecContext, codec, nullptr) < 0) {
		std::cerr << "Failed to open decoder" << std::endl;
		return -1;
	}

	return 0;
}

int udp_server_deinit(VideoParam* videoParam)
{
	// �1�7�1�7�1�7�1�7�1�7�1�7�0�6
	avcodec_close(videoParam->codecContext);
	avformat_close_input(&videoParam->formatContext);
	avformat_network_deinit();

	return 0;
}

void refresh_udp_frame(VideoParam* param, LockedFrame* l_frame) {

	AVPacket packet;

	// �1�7�1�7�0�0�1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�0�1�0�5
	while (true) {
		if (av_read_frame(param->formatContext, &packet) < 0) {
			continue;
		}

		if (packet.stream_index != param->videoStreamIndex) {
			continue;
		}

		// �1�7�1�7�1�7�1�7�1�7�1�7�0�1�0�5
		int ret = avcodec_send_packet(param->codecContext, &packet);
		if (ret < 0) {
			std::cerr << "Error sending a packet for decoding" << std::endl;
			continue;
		}

		AVFrame* frame = av_frame_alloc();
		if (!frame) {
			std::cerr << "Failed to alloc frame space" << std::endl;
			continue;
		}

		while (ret >= 0) {
			ret = avcodec_receive_frame(param->codecContext, frame);
			if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
				break;
			else if (ret < 0) {
				std::cerr << "Error decoding frame" << std::endl;
				break;
			}

			int buffer_length = av_image_get_buffer_size(AV_PIX_FMT_YUYV422, frame->width, frame->height, 1);
			if (buffer_length < 0) {
				std::cerr << "Error getting buffer size" << std::endl;
				break;
			}
			if (buffer_length > l_frame->SIZE) {
				std::cerr << "Insufficient locked frame buffer size" << std::endl;
				break;
			}

			std::unique_lock<std::mutex> _lock(l_frame->mutex);

			int output_length = av_image_copy_to_buffer(
				l_frame->buffer,
				buffer_length,
				frame->data,
				frame->linesize,
				AV_PIX_FMT_YUYV422,
				frame->width,
				frame->height,
				1
			);
			if (output_length < 0) {
				std::cerr << "Error copying frame to buffer" << std::endl;
				break;
			}
			l_frame->length = output_length;
			l_frame->width = frame->width;
			l_frame->height = frame->height;
		}

		// �1�7�0�5�1�7�1�7�1�7�1�7�1�8�1�7�1�7�1�7�0�6
		av_frame_free(&frame);
		av_packet_unref(&packet);
	}
}

int main(int argc, char** argv)
{
	uvc_vcam_t uvc1;
	VideoParam videoParam;
	LockedFrame locked_frame;

	if (argc < 3) {
		std::cerr << "Usage: " << argv[0] << " <port> <resolution>" << std::endl;
		return -1;
	}

	std::string port = argv[1];
	std::string resolution = argv[2];
	printf("Port: %s, Resolution: %s\n", port.c_str(), resolution.c_str());

	int width, height;
	if (resolution == "320x240") {
		width = 320;
		height = 240;
	} else if (resolution == "640x480") {
		width = 640;
		height = 480;
	} else if (resolution == "720x480") {
		width = 720;
		height = 480;
	} else if (resolution == "1280x720") {
		width = 1280;
		height = 720;
	} else if (resolution == "1280x960") {
		width = 1280;
		height = 960;
	} else if (resolution == "1366x768") {
		width = 1366;
		height = 768;
	} else if (resolution == "1920x1080") {
		width = 1920;
		height = 1080;
	} else {
		std::cerr << "Unrecognized resolution: " << resolution << std::endl;
		return -2;
	}

	uvc1.pid = 0xcc10;
	uvc1.vid = 0xbb10; //�1�7�1�7�1�7�3�9 �1�7�1�7�1�7�1�7�1�7�1�7�1�7�1�7�0�6�1�7�1�7�1�7�1�6�1�7
	uvc1.manu_fact = "Fanxiushu";
	uvc1.product = "test Virtual USB Camera";
	uvc1.frame_callback = frame_callback;
	uvc1.param = &locked_frame;

	void* vcam1 = vcam_create(&uvc1, width, height);
	if (vcam1 == NULL) {
		std::cerr << "Failed to create virtual camera" << std::endl;
		return -3;
	}

	if (udp_server_init(&videoParam, port, width, height) != 0) {
		std::cerr << "Failed to init udp server" << std::endl;
		return -4;
	}

	printf("Start forwarding frame...\n");

	// �1�7�1�7�1�7�1�7�0�0�0�5�1�7�1�9�1�7
	std::thread fetch_frame_thread(refresh_udp_frame, &videoParam, &locked_frame);

	fetch_frame_thread.join();

	vcam_destroy(vcam1);
	udp_server_deinit(&videoParam);

	return 0;
}
