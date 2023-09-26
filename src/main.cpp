//////Fanxiushu 2016-10-06

#include <Windows.h>
#include <stdio.h>
#include <iostream>
#include <thread>
#include "uvc_vcam.h"
#include "atomic_ringbuffer.hpp"

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
}

struct VideoParam
{
	AVFormatContext* formatContext;
	AVCodecContext* codecContext;
	AVCodecParameters* codecParameters;
	int videoStreamIndex;

	VideoParam() : formatContext(nullptr), codecContext(nullptr), codecParameters(nullptr), videoStreamIndex(-1) {}
};

static const std::size_t frameBufferSize = 100;

using arb_type = atomic_ringbuffer::atomic_ringbuffer<frame_t, frameBufferSize>;

static const int OUTPUT_BUFFER_SIZE = 1920 * 1080 * 4;

static uint8_t g_frame_buffer[OUTPUT_BUFFER_SIZE];


//// RGB -> YUV 从网络查询的算法
void rgb24_yuy2(void* rgb, void* yuy2, int width, int height)
{
	int R1, G1, B1, R2, G2, B2, Y1, U1, Y2, V1;
	unsigned char* pRGBData = (unsigned char *)rgb;
	unsigned char* pYUVData = (unsigned char *)yuy2;

	for (int i = 0; i<height; ++i)
	{
		for (int j = 0; j<width / 2; ++j)
		{
			B1 = *(pRGBData + (height - i - 1)*width * 3 + j * 6);
			G1 = *(pRGBData + (height - i - 1)*width * 3 + j * 6 + 1);
			R1 = *(pRGBData + (height - i - 1)*width * 3 + j * 6 + 2);
			B2 = *(pRGBData + (height - i - 1)*width * 3 + j * 6 + 3);
			G2 = *(pRGBData + (height - i - 1)*width * 3 + j * 6 + 4);
			R2 = *(pRGBData + (height - i - 1)*width * 3 + j * 6 + 5);
			
			Y1 = ((66 * R1 + 129 * G1 + 25 * B1 + 128) >> 8) + 16; 
			U1 = (((-38 * R1 - 74 * G1 + 112 * B1 + 128) >> 8) + ((-38 * R2 - 74 * G2 + 112 * B2 + 128) >> 8)) / 2 + 128;
			Y2 = ((66 * R2 + 129 * G2 + 25 * B2 + 128) >> 8) + 16;
			V1 = (((112 * R1 - 94 * G1 - 18 * B1 + 128) >> 8) + ((112 * R2 - 94 * G2 - 18 * B2 + 128) >> 8)) / 2 + 128;

			*(pYUVData + i*width * 2 + j * 4) =     max(min( Y1, 255), 0);
			*(pYUVData + i*width * 2 + j * 4 + 1) = max(min( U1, 255), 0);
			*(pYUVData + i*width * 2 + j * 4 + 2) = max(min( Y2, 255), 0);
			*(pYUVData + i*width * 2 + j * 4 + 3) = max(min( V1, 255), 0);
		}
	}
}

////////////////////
struct vcam_param
{
	HBITMAP hbmp;
	HDC hdc;
	void* rgb_data;

	int width;
	int height; 
	const char* text;
	int i_color;
	int           clr_flip;
	int           i_size; 
	int           sz_flip;
};

int create_dib(vcam_param* p, int w, int h)
{
	if (p->width == w && p->height == h && p->hbmp ) return 0;
	////
	if (p->hbmp)DeleteObject(p->hbmp);
	if (p->hdc)DeleteDC(p->hdc);
	p->hbmp = 0; p->hdc = 0;
	p->hdc = CreateCompatibleDC(NULL);

	BITMAPINFOHEADER bi; memset(&bi, 0, sizeof(bi));
	bi.biSize = sizeof(bi);
	bi.biWidth = w;
	bi.biHeight = h;
	bi.biPlanes = 1;
	bi.biBitCount = 24; //RGB
	bi.biCompression = BI_RGB;
	bi.biSizeImage = 0; 


	p->hbmp = CreateDIBSection(p->hdc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &p->rgb_data, NULL, 0);
	if (!p->hbmp) {
		p->rgb_data = 0; 
		printf("CreateDIBSection err=%d\n", GetLastError() );
		return -1;
	}
	SelectObject(p->hdc, p->hbmp); ///
	////
	p->width = w;
	p->height = h;

	p->clr_flip = 1;
	p->i_color = 0;

	p->i_size = 20;
	p->sz_flip = 2; ///

	return 0;
}

void draw_text(vcam_param* p)
{
	if (!p->hbmp) return;
	////
	int len = p->width*p->height * 3; //
	memset(p->rgb_data, p->i_color, len); /// 背景色渐变
	p->i_color += p->clr_flip;
	if (p->i_color <=0 || p->i_color >=245 ) p->clr_flip = -p->clr_flip; ///
	
	////
	p->i_size += p->sz_flip;
	if (p->i_size <= 10 || p->i_size >= 60 ) p->sz_flip = -p->sz_flip;

	HFONT font = CreateFont(p->i_size, p->i_size*3/4, 1, 0, 800, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, 0, 0, NULL);
	HFONT old = (HFONT)SelectObject(p->hdc, font);
	RECT rc = {0,0,p->width, p->height};
	SetBkMode(p->hdc, TRANSPARENT);
	SetTextColor(p->hdc, RGB(255,255-p->i_color%255,(p->i_color/3+20)%255 ));
	DrawText(p->hdc, p->text, strlen(p->text), &rc, DT_CENTER | DT_VCENTER|DT_SINGLELINE );
	SelectObject(p->hdc, old);
	DeleteObject(font); 
}

int frame_callback(frame_t* frame)
{
	arb_type* p = (arb_type*)frame->param;
	////
    memset(frame->buffer, 0xee, frame->length); ////
    printf("frame_len=%d,w=%d,h=%d\n", frame->length, frame->width, frame->height);

	// 从ringbuffer中取出一帧数据后，将其赋值给frame对象
	bool loop = false;
	do {
		try {
			
			frame_t rawFrame = p->read();

			frame->height = rawFrame.height;
			frame->width = rawFrame.width;
			
			int copy_length = rawFrame.data_length > frame->length ? frame->length : rawFrame.data_length;

			memcpy(frame->buffer, rawFrame.buffer, copy_length);

			if (rawFrame.buffer) {
				free(rawFrame.buffer);
				rawFrame.buffer = NULL;
			}

			loop = false;
		}
		catch (std::out_of_range e) {
			if (!loop) {
				std::cout << "Failed to fetch frame from ring" << std::endl;
			}
			loop = true;
			//等待一定毫秒
			Sleep(5);
		}
	} while (loop);

	frame->delay_msec = 25; ///每帧的停留时间， 毫秒， 

	return 0;
}

int udp_server_init(VideoParam* videoParam)
{
	avformat_network_init();

	// 打开输入流
	if (avformat_open_input(&videoParam->formatContext, "udp://localhost:17896", nullptr, nullptr) != 0) {
		// 处理打开输入流失败的情况
		return -1;
	}

	// 读取数据流信息
	if (avformat_find_stream_info(videoParam->formatContext, nullptr) < 0) {
		// 处理读取数据流信息失败的情况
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
		return -1;
	}

	// 初始化视频解码器
	videoParam->codecParameters = videoParam->formatContext->streams[videoParam->videoStreamIndex]->codecpar;
	const AVCodec* codec = avcodec_find_decoder(videoParam->codecParameters->codec_id);
	videoParam->codecContext = avcodec_alloc_context3(codec);
	avcodec_parameters_to_context(videoParam->codecContext, videoParam->codecParameters);
	avcodec_open2(videoParam->codecContext, codec, nullptr);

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

void fetch_udp_frame(VideoParam* param, arb_type *ringBuffer) {
	// 读取并解码视频帧
	AVPacket packet;

	while (true) {
		while (av_read_frame(param->formatContext, &packet) >= 0) {
			if (packet.stream_index == param->videoStreamIndex) {
				AVFrame* frame = av_frame_alloc();
				// 解码视频帧
				int ret = avcodec_send_packet(param->codecContext, &packet);
				if (ret < 0) {
					std::cerr << "Error sending a packet for decoding" << std::endl;
					break;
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

					ringBuffer->emplace(raw_frame);

				}

				av_frame_free(&frame);
			}
		}

	}

	// 释放数据包资源
	av_packet_unref(&packet);
}

int main(int argc, char** argv)
{
	uvc_vcam_t uvc1;
	VideoParam videoParam;
	arb_type ringBuffer;

	uvc1.pid = 0xcc10;
	uvc1.vid = 0xbb10; //乱造， 不能与真实的重复
	uvc1.manu_fact = "Fanxiushu";
	uvc1.product = "test Virtual USB Camera";
	uvc1.frame_callback = frame_callback;
	uvc1.param = &ringBuffer;

	void* vcam1 = vcam_create(&uvc1);

	if (udp_server_init(&videoParam) != 0) {
		std::cout << "Failed to init udp server" << std::endl;
		return -1;
	}

	// 创建取帧线程
	std::thread fetch_frame_thread(fetch_udp_frame, &videoParam, &ringBuffer);
	
	printf("any key exit\n");
	getchar();

	vcam_destroy(vcam1);
	udp_server_deinit(&videoParam);

	return 0;
}
