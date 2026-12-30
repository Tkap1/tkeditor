#pragma once
#define COBJMACROS
#include <d3d11.h>
#include <dxgi1_3.h>
#include <math.h>
#include "document.h"
#include "../build/vs.h"
#include "../build/ps.h"

typedef struct {
	float x, y, w, h, u, v;
	UINT color;
	float normal_x, normal_y, alpha_delta, strip_flags;
} Quad;

typedef struct {
	HDC dc;
	HFONT font;
	HBITMAP bitmap;
	void *pixels;
	ID3D11Texture2D *texture;
} GlyphAtlas;

static struct {
	ID3D11Device *device;
	ID3D11DeviceContext *ctx;
	IDXGISwapChain *swap;
	HANDLE frame_event;
	ID3D11RenderTargetView *target;
	GlyphAtlas atlas;
	ID3D11Buffer *instances;
	int font_size;
	UINT keys[1024];
	int cw, ch, width, height, used;
	HRESULT frame_error;
	Quad batch[4096];
} gpu;

enum { min_font_size = 6, default_font_size = 13, max_font_size = 48 };

static void free_atlas(GlyphAtlas atlas)
{
	if (atlas.dc) DeleteDC(atlas.dc);
	if (atlas.bitmap) DeleteObject(atlas.bitmap);
	if (atlas.font) DeleteObject(atlas.font);
	if (atlas.texture) ID3D11Texture2D_Release(atlas.texture);
}

static BOOL set_font_size(HWND window, int points)
{
	assert(!gpu.used && points >= min_font_size && points <= max_font_size);
	// Keep the current font usable until the entire replacement is ready.
	GlyphAtlas next = {0};
	next.dc = CreateCompatibleDC(NULL);
	next.font = CreateFontW(-MulDiv(points,GetDpiForWindow(window),72),0,0,0,
		FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,
		FIXED_PITCH,L"Consolas");
	TEXTMETRICW metrics;
	if (!next.dc || !next.font || !SelectObject(next.dc,next.font) ||
		!GetTextMetricsW(next.dc,&metrics)) goto failed;
	int cw = metrics.tmAveCharWidth, ch = metrics.tmHeight+2;
	BITMAPINFO info = {.bmiHeader = {sizeof(BITMAPINFOHEADER),cw,-ch,1,32,BI_RGB}};
	next.bitmap = CreateDIBSection(next.dc,&info,DIB_RGB_COLORS,&next.pixels,NULL,0);
	if (!next.bitmap || !SelectObject(next.dc,next.bitmap)) goto failed;
	D3D11_TEXTURE2D_DESC tex = {
		.Width = 32*cw, .Height = 32*ch, .MipLevels = 1, .ArraySize = 1,
		.Format = DXGI_FORMAT_B8G8R8A8_UNORM, .SampleDesc.Count = 1,
		.BindFlags = D3D11_BIND_SHADER_RESOURCE
	};
	ID3D11ShaderResourceView *view;
	if (FAILED(ID3D11Device_CreateTexture2D(gpu.device,&tex,NULL,&next.texture)) ||
		FAILED(ID3D11Device_CreateShaderResourceView(gpu.device,(ID3D11Resource*)next.texture,NULL,&view)))
		goto failed;
	ID3D11DeviceContext_PSSetShaderResources(gpu.ctx,0,1,&view);
	ID3D11ShaderResourceView_Release(view);
	free_atlas(gpu.atlas);
	gpu.atlas = next;
	gpu.font_size = points;
	gpu.cw = cw;
	gpu.ch = ch;
	memset(gpu.keys,0,sizeof(gpu.keys));
	return TRUE;
failed:
	free_atlas(next);
	return FALSE;
}

#define check(call) do { gpu.frame_error = (call); if (FAILED(gpu.frame_error)) return FALSE; } while (0)

static BOOL init_renderer(HWND window)
{
	DXGI_SWAP_CHAIN_DESC desc = {
		.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM,
		.SampleDesc.Count = 1, .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
		.BufferCount = 2, .OutputWindow = window, .Windowed = TRUE,
		.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
		.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT
	};
	D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
	HRESULT result = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL,
		0, &level, 1, D3D11_SDK_VERSION, &desc, &gpu.swap, &gpu.device, NULL, &gpu.ctx);
	if (FAILED(result))
		check(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_WARP, NULL,
			0, &level, 1, D3D11_SDK_VERSION, &desc, &gpu.swap, &gpu.device, NULL, &gpu.ctx));

	IDXGISwapChain2 *swap2;
	check(IDXGISwapChain_QueryInterface(gpu.swap,&IID_IDXGISwapChain2,(void**)&swap2));
	result = IDXGISwapChain2_SetMaximumFrameLatency(swap2,1);
	gpu.frame_event = IDXGISwapChain2_GetFrameLatencyWaitableObject(swap2);
	IDXGISwapChain2_Release(swap2);
	if (FAILED(result) || !gpu.frame_event) return FALSE;

	ID3D11Device *dev = gpu.device;
	ID3D11DeviceContext *ctx = gpu.ctx;
	ID3D11VertexShader *vs;
	ID3D11PixelShader *ps;
	check(ID3D11Device_CreateVertexShader(dev, vs_code, sizeof(vs_code), NULL, &vs));
	ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
	ID3D11VertexShader_Release(vs);
	check(ID3D11Device_CreatePixelShader(dev, ps_code, sizeof(ps_code), NULL, &ps));
	ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
	ID3D11PixelShader_Release(ps);

	D3D11_INPUT_ELEMENT_DESC elements[] = {
		{"RECT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_INSTANCE_DATA,1},
		{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,16,D3D11_INPUT_PER_INSTANCE_DATA,1},
		{"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,24,D3D11_INPUT_PER_INSTANCE_DATA,1},
		{"SWEEP",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,28,D3D11_INPUT_PER_INSTANCE_DATA,1}
	};
	ID3D11InputLayout *layout;
	check(ID3D11Device_CreateInputLayout(dev, elements, _countof(elements), vs_code, sizeof(vs_code), &layout));
	ID3D11DeviceContext_IASetInputLayout(ctx, layout);
	ID3D11InputLayout_Release(layout);
	ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	D3D11_BUFFER_DESC buffer = {.ByteWidth = sizeof(gpu.batch), .Usage = D3D11_USAGE_DYNAMIC,
		.BindFlags = D3D11_BIND_VERTEX_BUFFER, .CPUAccessFlags = D3D11_CPU_ACCESS_WRITE};
	check(ID3D11Device_CreateBuffer(dev, &buffer, NULL, &gpu.instances));
	UINT stride = sizeof(Quad), offset = 0;
	ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &gpu.instances, &stride, &offset);

	D3D11_BLEND_DESC blend = {.RenderTarget[0] = {
		TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
		D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL}};
	ID3D11BlendState *state;
	check(ID3D11Device_CreateBlendState(dev, &blend, &state));
	ID3D11DeviceContext_OMSetBlendState(ctx, state, NULL, UINT_MAX);
	ID3D11BlendState_Release(state);
	D3D11_SAMPLER_DESC sampler = {.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP,
		.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP, .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP,
		.ComparisonFunc = D3D11_COMPARISON_NEVER, .MaxAnisotropy = 1};
	ID3D11SamplerState *point;
	check(ID3D11Device_CreateSamplerState(dev, &sampler, &point));
	ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &point);
	ID3D11SamplerState_Release(point);

	return set_font_size(window,default_font_size);
}

static BOOL begin_frame(int width, int height, UINT clear_color)
{
	gpu.frame_error = S_OK;
	ID3D11DeviceContext *ctx = gpu.ctx;
	if (width != gpu.width || height != gpu.height || !gpu.target) {
		ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
		if (gpu.target) ID3D11RenderTargetView_Release(gpu.target);
		gpu.target = NULL;
		check(IDXGISwapChain_ResizeBuffers(gpu.swap, 0, width, height, DXGI_FORMAT_UNKNOWN,
			DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT));
		ID3D11Texture2D *back;
		check(IDXGISwapChain_GetBuffer(gpu.swap, 0, &IID_ID3D11Texture2D, (void**)&back));
		HRESULT hr = ID3D11Device_CreateRenderTargetView(gpu.device, (ID3D11Resource*)back,
			NULL, &gpu.target);
		ID3D11Texture2D_Release(back);
		check(hr);
		D3D11_VIEWPORT viewport = {0, 0, (float)width, (float)height, 0, 1};
		ID3D11DeviceContext_RSSetViewports(ctx, 1, &viewport);
		gpu.width = width;
		gpu.height = height;
	}
	const float background[] = {GetRValue(clear_color)/255.0f, GetGValue(clear_color)/255.0f, GetBValue(clear_color)/255.0f, 1};
	ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &gpu.target, NULL);
	ID3D11DeviceContext_ClearRenderTargetView(ctx, gpu.target, background);
	return TRUE;
}
#undef check

static void flush_batch(void)
{
	if (!gpu.used || FAILED(gpu.frame_error)) {
		gpu.used = 0;
		return;
	}
	D3D11_MAPPED_SUBRESOURCE map;
	ID3D11Resource *buffer = (ID3D11Resource*)gpu.instances;
	gpu.frame_error = ID3D11DeviceContext_Map(gpu.ctx, buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &map);
	if (SUCCEEDED(gpu.frame_error)) {
		memcpy(map.pData, gpu.batch, gpu.used*sizeof(Quad));
		ID3D11DeviceContext_Unmap(gpu.ctx, buffer, 0);
		ID3D11DeviceContext_DrawInstanced(gpu.ctx, 4, gpu.used, 0, 0);
	}
	gpu.used = 0;
}

// The upper word is zero or a UTF-16 low surrogate (DC00-DFFF).
// Its unused bit distinguishes the two GDI antialiasing masks in the cache.
enum { light_background_mask = 0x20000000 };

// Slot zero is a white mask for selection rectangles and the caret.
static Quad *draw_rgba(int x, int y, int w, int h, UINT color, UINT key)
{
	UINT slot = key ? 1 + key % 1023 : 0;
	if (gpu.used == _countof(gpu.batch)) flush_batch();
	if (gpu.keys[slot] != key+1) {
		if (gpu.keys[slot]) flush_batch(); // submit before overwriting a cached glyph
		RECT bounds = {0, 0, gpu.cw, gpu.ch};
		HDC dc = gpu.atlas.dc;
		if (key) {
			BOOL light = (key & light_background_mask) != 0;
			wchar_t chars[] = {(wchar_t)key, (wchar_t)((key & ~light_background_mask) >> 16)};
			// GDI adjusts edge intensity for the ink/background polarity.
			SetTextColor(dc,light ? 0 : 0xffffff);
			SetBkColor(dc,light ? 0xffffff : 0);
			ExtTextOutW(dc,0,1,ETO_OPAQUE,&bounds,chars,chars[1] ? 2 : 1,NULL);
			if (light) PatBlt(dc,0,0,gpu.cw,gpu.ch,DSTINVERT);
		} else PatBlt(dc,0,0,gpu.cw,gpu.ch,WHITENESS);
		GdiFlush();
		UINT left = slot%32*gpu.cw, top = slot/32*gpu.ch;
		D3D11_BOX box = {left, top, 0, left+gpu.cw, top+gpu.ch, 1};
		ID3D11DeviceContext_UpdateSubresource(gpu.ctx, (ID3D11Resource*)gpu.atlas.texture, 0,
			&box, gpu.atlas.pixels, gpu.cw*4, 0);
		gpu.keys[slot] = key+1;
	}
	Quad *quad = &gpu.batch[gpu.used++];
	*quad = (Quad){
		2.0f*x/gpu.width-1, 1-2.0f*y/gpu.height, 2.0f*w/gpu.width, -2.0f*h/gpu.height,
		(slot%32)/32.0f, (slot/32)/32.0f, color,0,0,0,0};
	return quad;
}

// Negative sweep flags encode the half-width of the edge transition in pixels.
static void draw_rounded_rect(int x, int y, int w, int h, int radius, UINT rgba, int blur)
{
	if (w <= 0 || h <= 0) return;
	Quad *q = draw_rgba(x-blur,y-blur,w+2*blur,h+2*blur,rgba,0);
	q->u = w*0.5f+blur;
	q->v = h*0.5f+blur;
	q->normal_x = (float)min(radius,min(w,h)/2);
	q->normal_y = (float)blur;
	q->strip_flags = blur ? -(float)blur : -0.5f;
}

// Each neighboring pair shares the same cross section at the bend.
typedef struct { double x, y, nx, ny, fade; } TrailSection;

static void draw_strip(TrailSection a, TrailSection b, BOOL first, BOOL last,
	double scale, UINT color, double opacity)
{
	if (gpu.used == _countof(gpu.batch)) flush_batch();
	double sx = 2.0/gpu.width, sy = -2.0/gpu.height;
	double ra = sqrt(a.nx*a.nx+a.ny*a.ny), rb = sqrt(b.nx*b.nx+b.ny*b.ny);
	assert(ra > 0 && rb > 0);
	// Add one pixel outside the visible stroke for antialiasing.
	if (first) { a.x -= a.ny/ra; a.y += a.nx/ra; }
	if (last) { b.x += b.ny/rb; b.y -= b.nx/rb; }
	double sa = scale+1/ra, sb = scale+1/rb;
	gpu.batch[gpu.used++] = (Quad){
		(float)(a.x*sx-1), (float)(a.y*sy+1), (float)(b.x*sx-1), (float)(b.y*sy+1),
		(float)(a.nx*sa*sx), (float)(a.ny*sa*sy), color | ((UINT)(a.fade*opacity*255+0.5)<<24),
		(float)(b.nx*sb*sx), (float)(b.ny*sb*sy), (float)((b.fade-a.fade)*opacity),
		(float)(1+first+2*last)};
}

static void draw_quad(int x, int y, int w, int h, UINT color, UINT key)
{
	draw_rgba(x,y,w,h,color | 0xff000000u,key);
}

// Blend only the edges of a fractional rectangle. Text stays pixel aligned.
static void draw_smooth_rect(double x, double y, int w, int h, UINT color, UINT opacity)
{
	int left = (int)floor(x), top = (int)floor(y);
	double dx = x-left, dy = y-top;
	if (!dx && !dy) { draw_rgba(left,top,w,h,color | (opacity<<24),0); return; }
	int xs[] = {left,left+1,left+w,left+w+1};
	int ys[] = {top,top+1,top+h,top+h+1};
	double horizontal[] = {1-dx,1,dx}, vertical[] = {1-dy,1,dy};
	for (int j = 0; j < 3; ++j) {
		for (int i = 0; i < 3; ++i) {
			UINT alpha = (UINT)(opacity*horizontal[i]*vertical[j]+0.5);
			if (alpha) draw_rgba(xs[i],ys[j],xs[i+1]-xs[i],ys[j+1]-ys[j],color | (alpha<<24),0);
		}
	}
}

static void shutdown_renderer(void)
{
	if (gpu.frame_event) CloseHandle(gpu.frame_event);
	free_atlas(gpu.atlas);
	if (gpu.target) ID3D11RenderTargetView_Release(gpu.target);
	if (gpu.instances) ID3D11Buffer_Release(gpu.instances);
	if (gpu.swap) IDXGISwapChain_Release(gpu.swap);
	if (gpu.ctx) ID3D11DeviceContext_Release(gpu.ctx);
	if (gpu.device) ID3D11Device_Release(gpu.device);
}
