//////Fanxiushu 2016-10-06

#include <Windows.h>
#include <stdio.h>
#include <iostream>
#include <thread>
#include <vector>
#include "uvc_vcam.h"
#include "ProducerConsumerQueue.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
#include <libavutil/log.h>
#include <libavutil/error.h>
}

static const std::size_t frameBufferSize = 1000;

struct VideoParam
{
	AVFormatContext* formatContext;
	AVCodecContext* codecContext;
	AVCodecParameters* codecParameters;
	int videoStreamIndex;

	VideoParam() : formatContext(nullptr), codecContext(nullptr), codecParameters(nullptr), videoStreamIndex(-1) {}
};


static const int OUTPUT_BUFFER_SIZE = 1920 * 1080 * 4;

static uint8_t g_frame_buffer[OUTPUT_BUFFER_SIZE];


int frame_callback(frame_t* frame)
{
	ProducerConsumerQueue<frame_t>* p = (ProducerConsumerQueue<frame_t>*)frame->param;
    memset(frame->buffer, 0xee, frame->length); 
			
	frame_t rawFrame = p->pop();

	std::cout << "queue size:" << p->size() << std::endl;

	frame->height = rawFrame.height;
	frame->width = rawFrame.width;
	frame->length = rawFrame.length;

	memcpy(frame->buffer, rawFrame.buffer, rawFrame.length);

	if (rawFrame.buffer) {
		free(rawFrame.buffer);
		rawFrame.buffer = NULL;
	}

	frame->delay_msec = 33; ///每帧的停留时间， 毫秒， 

	return 0;
}

int udp_server_init(VideoParam* videoParam)
{
	avformat_network_init();

	av_log_set_level(AV_LOG_TRACE);

	// 设置输入流参数
	const AVInputFormat* format= av_find_input_format("rawvideo");
	if (!format) {
		std::cerr << "Failed to find input format" << std::endl;
		return 0;
	}

	AVDictionary* format_opts = NULL;
	av_dict_set(&format_opts, "pix_fmt", "yuyv422", 0);
	av_dict_set(&format_opts, "video_size", "1280x720", 0);
	av_dict_set(&format_opts, "overrun_nonfatal", "1", 0);
	av_dict_set(&format_opts, "fifo_size", "50000000", 0);

	// 打开输入流
	int ret = avformat_open_input(&videoParam->formatContext, "udp://localhost:17896", format, &format_opts);
	if (ret != 0) {
		char errorBuffer[AV_ERROR_MAX_STRING_SIZE];
		av_strerror(ret, errorBuffer, AV_ERROR_MAX_STRING_SIZE);
		std::cerr << "Failed to open input stream: " << errorBuffer << std::endl;
		return -1;
	}

	// 读取数据流信息
	if (avformat_find_stream_info(videoParam->formatContext, nullptr) < 0) {
		// 处理读取数据流信息失败的情况
		std::cerr << "Failed to read input stream info" << std::endl;
		return -1;
	}

	// 寻找视频流索引
	videoParam->videoStreamIndex = -1;
	for (unsigned int i = 0; i < videoParam->formatContext->nb_streams; i++) {
		if (videoParam->formatContext->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
			videoParam->videoStreamIndex = i;
			break;
		}
	}

	if (videoParam->videoStreamIndex == -1) {
		// 处理未找到视频流的情况
		std::cerr << "Failed to find input stream" << std::endl;
		return -1;
	}

	// 初始化视频解码器
	videoParam->codecParameters = videoParam->formatContext->streams[videoParam->videoStreamIndex]->codecpar;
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
		std::cerr << "Failed to copy decoder param to context" << std::endl;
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
	// 清理资源
	avcodec_close(videoParam->codecContext);
	avformat_close_input(&videoParam->formatContext);
	avformat_network_deinit();

	return 0;
}

void fetch_udp_frame(VideoParam* param, ProducerConsumerQueue<frame_t>* frameQueue) {
	// 读取并解码视频帧
	AVPacket packet;

	while (true) {
		if (av_read_frame(param->formatContext, &packet) < 0) {
			continue;
		}
		if (packet.stream_index != param->videoStreamIndex) {
			continue;
		}

		AVFrame* frame = av_frame_alloc();
		if (!frame) {
			std::cerr << "Failed to alloc frame space" << std::endl;
			continue;
		}

		// 解码视频帧
		int ret = avcodec_send_packet(param->codecContext, &packet);
		if (ret < 0) {
			std::cerr << "Error sending a packet for decoding" << std::endl;
			av_frame_free(&frame);
			continue;
		}

		while (ret >= 0) {
			ret = avcodec_receive_frame(param->codecContext, frame);
			if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
				break;
			else if (ret < 0) {
				std::cerr << "Error during decoding" << std::endl;
				break;
			}

			memset(g_frame_buffer, 0, OUTPUT_BUFFER_SIZE);

			// 将解码后的帧数据复制到输出缓冲区中
			int outputSize = av_image_copy_to_buffer(g_frame_buffer, OUTPUT_BUFFER_SIZE,
				frame->data, frame->linesize,
				(enum AVPixelFormat)param->codecParameters->format, frame->width, frame->height, 1);
			if (outputSize < 0) {
				std::cerr << "Error copying frame to buffer" << std::endl;
				break;
			}

			// 将帧数据保存到ringBuffer中
			frame_t raw_frame = { 0 };
			raw_frame.buffer = (char*)malloc(outputSize);
			if (NULL == raw_frame.buffer) {
				std::cerr << "Error copying frame to buffer" << std::endl;
				break;
			}
			memset(raw_frame.buffer, 0xee, outputSize);
			memcpy(raw_frame.buffer, g_frame_buffer, outputSize);

			raw_frame.data_length = outputSize;
			raw_frame.length = outputSize;
			raw_frame.length = outputSize;
			raw_frame.width = frame->width;
			raw_frame.height = frame->height;

			frameQueue->push(raw_frame);

		}

		av_frame_free(&frame);

	}

	// 释放数据包资源
	av_packet_unref(&packet);
}

int main(int argc, char** argv)
{
	uvc_vcam_t uvc1;
	VideoParam videoParam;
	ProducerConsumerQueue<frame_t> frameQueue(frameBufferSize);

	uvc1.pid = 0xcc10;
	uvc1.vid = 0xbb10; //乱造， 不能与真实的重复
	uvc1.manu_fact = "Fanxiushu";
	uvc1.product = "test Virtual USB Camera";
	uvc1.frame_callback = frame_callback;
	uvc1.param = &frameQueue;

	void* vcam1 = vcam_create(&uvc1);

	if (udp_server_init(&videoParam) != 0) {
		std::cout << "Failed to init udp server" << std::endl;
		return -1;
	}

	// 创建取帧线程
	std::thread fetch_frame_thread(fetch_udp_frame, &videoParam, &frameQueue);
	
	printf("any key exit\n");
	getchar();

	vcam_destroy(vcam1);
	udp_server_deinit(&videoParam);

	return 0;
}
