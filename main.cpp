#include <myos>
#include <unistd.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <vector>

#define USE_SHADOW 0   // 1=3D 구 셰이딩, 0=2D 평면 아이콘(임시)

// ───────────────────────── 색 유틸 ─────────────────────────
static inline uint32_t pack(int r, int g, int b) {
	if (r < 0) r = 0; else if (r > 255) r = 255;
	if (g < 0) g = 0; else if (g > 255) g = 255;
	if (b < 0) b = 0; else if (b > 255) b = 255;
	return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}
// src 를 a(0~1) 비중으로, 나머지는 dst
static inline uint32_t blend(uint32_t src, uint32_t dst, double a) {
	if (a <= 0) return dst;
	if (a >= 1) return src;
	int sr = (src >> 16) & 0xFF, sg = (src >> 8) & 0xFF, sb = src & 0xFF;
	int dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
	return pack((int)(sr * a + dr * (1 - a) + 0.5),
	            (int)(sg * a + dg * (1 - a) + 0.5),
	            (int)(sb * a + db * (1 - a) + 0.5));
}
// 가산 혼합(클램프) — 별/후광처럼 빛을 더할 때
static inline uint32_t addsat(uint32_t a, uint32_t b) {
	int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
	int br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
	return pack(ar + br, ag + bg, ab + bb);
}

// ───────────── 셰이딩된 구(행성) 를 gbuf에 직접 ─────────────
static void draw_sphere(uint32_t* buf, int64_t W, int64_t H,
                        double ccx, double ccy, double rr,
                        uint32_t col, double bright,
                        double Lx, double Ly, double Lz) {   // 광원 방향(호출측에서 태양 쪽으로)
	if (rr < 0.5) rr = 0.5;
	int64_t r = (int64_t)(rr + 1.0);
	int64_t icx = (int64_t)(ccx + 0.5), icy = (int64_t)(ccy + 0.5);
	double inv = 1.0 / rr;
	double R = (col >> 16) & 0xFF, G = (col >> 8) & 0xFF, B = col & 0xFF;
	for (int64_t dy = -r; dy <= r; dy++) {
		int64_t py = icy + dy; if (py < 0 || py >= H) continue;
		for (int64_t dx = -r; dx <= r; dx++) {
			int64_t px = icx + dx; if (px < 0 || px >= W) continue;
			double dist = sqrt((double)(dx * dx + dy * dy));
			double cov = rr - dist; if (cov <= 0) continue;        // 디스크 밖
			uint32_t cc;
#if USE_SHADOW
			double nx = dx * inv, ny = dy * inv;                   // 표면 법선
			double nz2 = 1.0 - nx * nx - ny * ny; if (nz2 < 0) nz2 = 0;
			double nz = sqrt(nz2);
			double lam = nx * Lx + ny * Ly + nz * Lz; if (lam < 0) lam = 0;
			double shade = (0.45 + 0.55 * lam) * bright;           // 방향광(그림자)
			cc = pack((int)(R * shade), (int)(G * shade), (int)(B * shade));
#else
			(void)Lx; (void)Ly; (void)Lz; (void)inv;               // 2D 평면 아이콘(임시)
			double rt = dist / rr;                                 // 0 중심 ~ 1 가장자리
			double shade = (rt > 0.86 ? 0.6 : 1.0) * bright;       // 평면 채움 + 얇은 테두리
			cc = pack((int)(R * shade), (int)(G * shade), (int)(B * shade));
#endif
			int64_t idx = py * W + px;
			if (cov < 1.0) cc = blend(cc, buf[idx], cov);          // 실루엣 AA
			buf[idx] = cc;
		}
	}
}

// ───────────── 발광하는 태양 디스크 ─────────────
static void draw_sun(uint32_t* buf, int64_t W, int64_t H,
                     double ccx, double ccy, double rr) {
	int64_t r = (int64_t)(rr + 1.0);
	int64_t icx = (int64_t)(ccx + 0.5), icy = (int64_t)(ccy + 0.5);
	const uint32_t coreC = 0xFFFDF0;   // 흰노랑(중심)
	const uint32_t midC  = 0xFFD86A;   // 노랑
	const uint32_t edgeC = 0xFF8A2E;   // 주황(가장자리)
	for (int64_t dy = -r; dy <= r; dy++) {
		int64_t py = icy + dy; if (py < 0 || py >= H) continue;
		for (int64_t dx = -r; dx <= r; dx++) {
			int64_t px = icx + dx; if (px < 0 || px >= W) continue;
			double dist = sqrt((double)(dx * dx + dy * dy));
			double cov = rr - dist; if (cov <= 0) continue;
			double t = dist / rr; if (t > 1) t = 1;
			uint32_t cc;
			if (t < 0.55) cc = blend(coreC, midC, 1.0 - t / 0.55);
			else          cc = blend(midC, edgeC, 1.0 - (t - 0.55) / 0.45);
			int64_t idx = py * W + px;
			if (cov < 1.0) cc = blend(cc, buf[idx], cov);
			buf[idx] = cc;
		}
	}
}

// ───────────── 궤도 링(호) — 앞/뒤 반쪽만, 얇은 흰선 ─────────────
static void draw_ring_arc(uint32_t* buf, int64_t W, int64_t H,
                          double ccx, double ccy, double rx, double ry,
                          bool front, double alpha) {
	int steps = (int)(MATH_PI * (rx + ry)); if (steps < 90) steps = 90;
	double dstep = 2.0 * MATH_PI / steps;
	for (int k = 0; k < steps; k++) {
		double th = k * dstep, s = sin(th);
		if ((s > 0) != front) continue;              // 원하는 반쪽만(앞=sinθ>0)
		int64_t px = (int64_t)(ccx + rx * cos(th) + 0.5);
		int64_t py = (int64_t)(ccy + ry * s + 0.5);
		if (px < 0 || px >= W || py < 0 || py >= H) continue;
		int64_t idx = py * W + px;
		buf[idx] = blend(0xFFFFFF, buf[idx], alpha);
	}
}

// 색 밝기 스케일
static inline uint32_t scol(uint32_t c, double f) {
	return pack((int)(((c >> 16) & 0xFF) * f), (int)(((c >> 8) & 0xFF) * f), (int)((c & 0xFF) * f));
}

// 행성 원 안쪽에만 가로 밴드(줄무늬) — ry0..ry1 은 중심 기준 상대 y
static void band_on_planet(uint32_t* buf, int64_t W, int64_t H,
                           double pcx, double pcy, double pr,
                           double ry0, double ry1, uint32_t col, double a) {
	int64_t y0 = (int64_t)(pcy + ry0), y1 = (int64_t)(pcy + ry1);
	for (int64_t y = y0; y <= y1; y++) {
		if (y < 0 || y >= H) continue;
		double dy = y - pcy, w2 = pr * pr - dy * dy; if (w2 <= 0) continue;
		double half = sqrt(w2);
		int64_t x0 = (int64_t)(pcx - half), x1 = (int64_t)(pcx + half);
		for (int64_t x = x0; x <= x1; x++) {
			if (x < 0 || x >= W) continue;
			buf[y * W + x] = blend(col, buf[y * W + x], a);
		}
	}
}

// 행성 원 안쪽에만 반점(블롭)
static void blob_on_planet(uint32_t* buf, int64_t W, int64_t H,
                           double pcx, double pcy, double pr,
                           double bx, double by, double br, uint32_t col, double a) {
	int64_t ri = (int64_t)(br + 1.0);
	int64_t icx = (int64_t)(bx + 0.5), icy = (int64_t)(by + 0.5);
	for (int64_t dy = -ri; dy <= ri; dy++) {
		int64_t py = icy + dy; if (py < 0 || py >= H) continue;
		for (int64_t dx = -ri; dx <= ri; dx++) {
			int64_t px = icx + dx; if (px < 0 || px >= W) continue;
			double cov = br - sqrt((double)(dx * dx + dy * dy)); if (cov <= 0) continue;
			double pdx = px - pcx, pdy = py - pcy;
			if (pdx * pdx + pdy * pdy > (pr - 0.5) * (pr - 0.5)) continue;   // 행성 밖 클립
			double aa = a * (cov < 1.0 ? cov : 1.0);
			buf[py * W + px] = blend(col, buf[py * W + px], aa);
		}
	}
}

// ───────────── 행성답게: 줄무늬 밴드 + 극관 + 반점 ─────────────
static void draw_planet_decor(uint32_t* buf, int64_t W, int64_t H,
                              double cx, double cy, double r, uint32_t col, int idx) {
	if (r < 8.0) return;
	uint32_t dark = scol(col, 0.74);
	uint32_t lite = blend(0xFFFFFF, col, 0.30);
	band_on_planet(buf, W, H, cx, cy, r, -0.46 * r, -0.30 * r, dark, 0.35);  // 어두운 띠
	band_on_planet(buf, W, H, cx, cy, r, -0.10 * r, -0.02 * r, lite, 0.22);  // 밝은 가는 띠
	band_on_planet(buf, W, H, cx, cy, r,  0.12 * r,  0.30 * r, dark, 0.30);  // 어두운 띠
	double ox = (((idx * 37) % 7) - 3) * 0.07 * r;                           // 반점 변주
	blob_on_planet(buf, W, H, cx, cy, r, cx - 0.24 * r + ox, cy - 0.16 * r, 0.17 * r, dark, 0.40);
	blob_on_planet(buf, W, H, cx, cy, r, cx + 0.30 * r - ox, cy + 0.20 * r, 0.12 * r, dark, 0.34);
}

// ───────────── 채운 사각형(아이콘 부품) ─────────────
static void fill_rect(uint32_t* buf, int64_t W, int64_t H,
                      int64_t x0, int64_t y0, int64_t x1, int64_t y1, uint32_t col, double a) {
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > W - 1) x1 = W - 1;
	if (y1 > H - 1) y1 = H - 1;
	for (int64_t y = y0; y <= y1; y++)
		for (int64_t x = x0; x <= x1; x++) { int64_t i = y * W + x; buf[i] = blend(col, buf[i], a); }
}

// ───────────── 바탕화면 아이콘 (0=파일 1=폴더 2=콘솔) ─────────────
// (cx,cy)=중심, s=반지름(≈화면상 크기), bright=깊이 밝기
static void draw_icon(uint32_t* buf, int64_t W, int64_t H,
                      double cx, double cy, double s, int type, double bright) {
	if (s < 4) s = 4;
	auto C = [&](uint32_t c) { return scol(c, bright); };
	int64_t ix = (int64_t)(cx + 0.5), iy = (int64_t)(cy + 0.5);

	if (type == 1) {                                   // 폴더
		int64_t w = (int64_t)(s * 1.7), h = (int64_t)(s * 1.2);
		int64_t x0 = ix - w / 2, y0 = iy - h / 2, x1 = ix + w / 2, y1 = iy + h / 2;
		int64_t tabW = (int64_t)(w * 0.45), tabH = (int64_t)(h * 0.26);
		fill_rect(buf, W, H, x0, y0 - tabH, x0 + tabW, y0 + 2, C(0xC98F2E), 1.0);  // 탭
		fill_rect(buf, W, H, x0, y0, x1, y1, C(0xC98F2E), 1.0);                    // 뒷판
		fill_rect(buf, W, H, x0, y0 + tabH / 2, x1, y1, C(0xEAB94F), 1.0);         // 앞판
		fill_rect(buf, W, H, x0, y0 + tabH / 2, x1, y0 + tabH / 2 + (int64_t)(s * 0.10), C(0xF3CC6B), 1.0); // 하이라이트
	} else if (type == 2) {                            // 콘솔
		int64_t w = (int64_t)(s * 1.8), h = (int64_t)(s * 1.35);
		int64_t x0 = ix - w / 2, y0 = iy - h / 2, x1 = ix + w / 2, y1 = iy + h / 2;
		int64_t barH = (int64_t)(h * 0.24);
		fill_rect(buf, W, H, x0, y0, x1, y1, C(0x1B1F2B), 1.0);                    // 본체
		fill_rect(buf, W, H, x0, y0, x1, y0 + barH, C(0x333A50), 1.0);             // 타이틀바
		uint32_t g = C(0x6EE787);
		int64_t px = x0 + (int64_t)(w * 0.20), py = iy + (int64_t)(h * 0.10);
		int64_t u = (int64_t)(s * 0.18); if (u < 1) u = 1;
		for (int64_t k = 0; k <= u; k++) {                                        // '>' 셰브론
			fill_rect(buf, W, H, px + k, py - u + k, px + k + 1, py - u + k + 1, g, 1.0);
			fill_rect(buf, W, H, px + k, py + u - k, px + k + 1, py + u - k + 1, g, 1.0);
		}
		fill_rect(buf, W, H, px + 2 * u + u / 2, py - u, px + 2 * u + u / 2 + u, py + u, g, 1.0); // 커서
	} else {                                           // 파일(문서)
		int64_t w = (int64_t)(s * 1.25), h = (int64_t)(s * 1.6);
		int64_t x0 = ix - w / 2, y0 = iy - h / 2, x1 = ix + w / 2, y1 = iy + h / 2;
		int64_t fold = (int64_t)(s * 0.5);
		uint32_t page = C(0xF2F2F5), foldc = C(0xC2C7D2), line = C(0x9AA2B0);
		for (int64_t y = y0; y <= y1; y++) {
			if (y < 0 || y >= H) continue;
			for (int64_t x = x0; x <= x1; x++) {
				if (x < 0 || x >= W) continue;
				int64_t a = x - (x1 - fold), b = y - y0;      // 우상단 접힘 영역
				if (a > 0 && b < fold) {
					if (b < a) continue;                      // 잘린 모서리(배경 노출)
					buf[y * W + x] = foldc; continue;         // 접힌 삼각
				}
				buf[y * W + x] = page;
			}
		}
		int64_t lx0 = x0 + (int64_t)(w * 0.18), lx1 = x1 - (int64_t)(w * 0.18);
		for (int t = 0; t < 3; t++) {                                             // 글줄 3개
			int64_t ly = y0 + (int64_t)(h * (0.45 + 0.17 * t));
			int64_t rxe = (t == 2) ? (lx0 + (lx1 - lx0) / 2) : lx1;
			fill_rect(buf, W, H, lx0, ly, rxe, ly + (int64_t)(s * 0.09), line, 1.0);
		}
	}
}

struct Planet {
	double theta, omega;     // 공전 각 / 각속도
	double base;             // 기본 반지름(px)
	uint32_t color;
	int type;                // 0=파일 1=폴더 2=콘솔
	double rx, ry, depthAmp; // 궤도 반경(고정)
	double z;                // 이번 프레임 깊이(정렬용)
	double fx, fy, fr;       // 이번 프레임 화면상 중심/반지름
	int64_t sx, sy, sr;      // 정수(클릭 히트테스트용)
};

int main() {
	Ginfo screen; get_ginfo(&screen);
	int64_t W = (int64_t)screen.width, H = (int64_t)screen.height;

	Window* window = new Window({ 0, 0, screen.width, screen.height },
	                            WINDOW_NOHEADER | WINDOW_NOBORDER, WINDOW_EX_GUI);
	uint32_t* gbuf = (uint32_t*)window->gbuf;

	// ───── 행성계 구성(지금은 고정 N개; 나중에 @/desktop readdir로 교체) ─────
	static const uint32_t palette[] = {
		0x9FB4C9,   // 창백한 청회색
		0xE0B978,   // 모래빛
		0x5AA0E6,   // 지구 블루
		0xC8553B,   // 화성 레드
		0x8E6FD0,   // 보랏빛
	};
	const int N = 5;
	std::vector<Planet> planets;
	const double golden = 2.39996323;        // 황금각: RNG 없이 고르게 분산
	const double planetScale = 3.5;          // 행성 크기 배율(키울수록 크고 서로 가까움)
	double unit = (W < H ? W : H) / 100.0;   // 화면 기준 단위
	for (int i = 0; i < N; i++) {
		Planet p;
		p.base  = unit * planetScale * (1.0 + 0.18 * ((i * 2) % 5)); // 대략 반지름 27~46px
		p.color = palette[i % 5];
		p.type  = i % 3;          // 파일/폴더/콘솔 섞어 배정(미리보기)
		p.theta = golden * i;
		p.omega = 0;
		planets.push_back(p);
	}

	// ───── 카메라 / 궤도 기하 ─────
	const double tiltDeg = 66.0;                         // 카메라 기울기(클수록 더 눕혀 옆으로 넓게)
	const double cosp = cos(tiltDeg * MATH_PI / 180.0);  // ry/rx 비율(60°→0.5)
	const double sinp = sin(tiltDeg * MATH_PI / 180.0);  // 깊이 진폭 계수(60°→0.866)
	const double cx = W / 2.0, cy = H / 2.0;
	const double margin = 4.0;
	const double fill = 1.05;                            // >1이면 가장자리로 넘쳐 꽉 찬 느낌(삐져나감 허용)
	double maxRx_h = W / 2.0 - margin;                   // 행성 중심이 화면 끝까지 → 디스크는 걸쳐 넘침
	double maxRx_v = (H / 2.0 - margin) / cosp;
	double maxRx = (maxRx_h < maxRx_v ? maxRx_h : maxRx_v) * fill;
	if (maxRx < 10) maxRx = 10;
	double depthAmpOut = maxRx * sinp;
	double camD = 3.5 * depthAmpOut;                     // 원근 세기(앞 1.4배/뒤 0.78배)
	double sunR = (W < H ? W : H) / 14.0;

	// ── 궤도 반경: 옆(z≈0, 같은 깊이)에서 충돌 안 나게 "간격 ≥ 양쪽 반지름 합 + 여유" 배치 ──
	const double K = 45.0;                               // 공전 속도 상수(조절 가능)
	double pad = unit * 1.2;                             // 궤도 간 최소 여유
	const double firstGap = unit * 4.5;                  // 태양~첫 행성 간격(키우면 더 멀어짐)
	double minRx = sunR + planets[0].base + firstGap;    // 첫 궤도: 태양에서 띄움
	planets[0].rx = minRx;
	for (int i = 1; i < N; i++)                          // 누적: 반지름 합 + 여유만큼 벌림
		planets[i].rx = planets[i - 1].rx + planets[i - 1].base + planets[i].base + pad;
	double outer = planets[N - 1].rx;
	if (outer > maxRx) {                                 // 안 들어감 → 전체 축소(행성도 같이)
		double s = maxRx / outer;
		for (int i = 0; i < N; i++) { planets[i].base *= s; planets[i].rx *= s; }
	} else if (outer > minRx) {                          // 남음 → 간격 비례 확대, 가장자리까지
		double s = (maxRx - minRx) / (outer - minRx);
		for (int i = 1; i < N; i++)
			planets[i].rx = minRx + (planets[i].rx - minRx) * s;
	}
	for (int i = 0; i < N; i++) {
		planets[i].ry = planets[i].rx * cosp;
		planets[i].depthAmp = planets[i].rx * sinp;
		planets[i].omega = K / (planets[i].rx * sqrt(planets[i].rx)); // ω = K·rx^(-1.5)
	}

	// ───── 정적 배경 1회 생성: 그라데이션 + 성운 + 별 + 태양 후광 ─────
	uint32_t* bg = (uint32_t*)malloc((size_t)W * H * 4);
	if (bg) {
		double glowS = (W < H ? W : H) * 0.55; double glowS2 = glowS * glowS;
		double haloS = sunR * 2.4;             double haloS2 = haloS * haloS;
		double nb1x = cx - W * 0.22, nb1y = cy - H * 0.20;   // 성운 블롭 2개
		double nb2x = cx + W * 0.24, nb2y = cy + H * 0.22;
		double nbS = (W < H ? W : H) * 0.28; double nbS2 = nbS * nbS;
		for (int64_t y = 0; y < H; y++) {
			for (int64_t x = 0; x < W; x++) {
				double dcx = x - cx, dcy = y - cy, d2 = dcx * dcx + dcy * dcy;
				int bR = 5, bG = 6, bB = 14;                         // 짙은 남색 바탕
				double g = glowS2 / (glowS2 + d2);                   // 중앙 은하광
				bR += (int)(18 * g); bG += (int)(20 * g); bB += (int)(40 * g);
				double n1 = nbS2 / (nbS2 + (x - nb1x) * (x - nb1x) + (y - nb1y) * (y - nb1y));
				double n2 = nbS2 / (nbS2 + (x - nb2x) * (x - nb2x) + (y - nb2y) * (y - nb2y));
				bR += (int)(40 * n1 * n1) + (int)(14 * n2 * n2);     // 성운(가산)
				bG += (int)(22 * n1 * n1) + (int)(26 * n2 * n2);
				bB += (int)(60 * n1 * n1) + (int)(54 * n2 * n2);
				double h = haloS2 / (haloS2 + d2); double hh = h * h; // 태양 후광
				bR += (int)(120 * hh); bG += (int)(78 * hh); bB += (int)(30 * hh);
				bg[y * W + x] = pack(bR, bG, bB);
			}
		}
		uint32_t rng = 0x9E3779B9u;                                  // 별필드(정적)
		auto nxt = [&]() { rng = rng * 1664525u + 1013904223u; return rng; };
		int stars = (int)(W * H / 1400);
		for (int k = 0; k < stars; k++) {
			int64_t sx = nxt() % W, sy = nxt() % H;
			uint32_t q = nxt(); int tier = q & 0xFF;
			int64_t idx = sy * W + sx;
			if (tier > 252) {                                        // 밝은 별(2x2+색)
				uint32_t c = ((q >> 8) & 1) ? 0xFFF0D8 : 0xD8E6FF;
				bg[idx] = addsat(bg[idx], c);
				if (sx + 1 < W) bg[idx + 1] = addsat(bg[idx + 1], blend(c, 0, 0.5));
				if (sy + 1 < H) bg[idx + W] = addsat(bg[idx + W], blend(c, 0, 0.5));
			} else if (tier > 232) {                                 // 중간
				bg[idx] = addsat(bg[idx], 0x9098A8);
			} else if (tier > 150) {                                 // 흐린
				int b = 24 + (tier & 0x1F);
				bg[idx] = addsat(bg[idx], pack(b, b, b + 4));
			}
		}
	}

	// ───── 반짝이는 별(동적) ─────
	std::vector<POINT> twinkle; std::vector<double> tphase;
	{
		uint32_t rng = 0x1234567u;
		auto nxt = [&]() { rng = rng * 1664525u + 1013904223u; return rng; };
		for (int k = 0; k < 40; k++) {
			twinkle.push_back({ (int64_t)(nxt() % W), (int64_t)(nxt() % H) });
			tphase.push_back((nxt() % 628) / 100.0);
		}
	}

	int64_t mouseX = 0, mouseY = 0; bool haveMouse = false;   // 커서(mydisplay가 전달)
	const double hoverBand = unit * 5.0;   // 커서가 궤도에 이만큼 가까우면 반응
	const double hoverEase = 0.2;          // 커서 각도로 미끄러지는 속도
	uint64_t frame = 0;

	auto render = [&]() {
		if (bg) memcpy(gbuf, bg, (size_t)W * H * 4);
		else    memset(gbuf, 0, (size_t)W * H * 4);

		// 반짝임
		for (size_t k = 0; k < twinkle.size(); k++) {
			double b = 0.45 + 0.55 * sin(frame * 0.12 + tphase[k]); if (b < 0) b = 0;
			uint32_t c = blend(0xFFF4E0, 0, b);
			int64_t x = twinkle[k].x, y = twinkle[k].y, idx = y * W + x;
			gbuf[idx] = addsat(gbuf[idx], c);
			if (x + 1 < W) gbuf[idx + 1] = addsat(gbuf[idx + 1], blend(c, 0, 0.5));
			if (y + 1 < H) gbuf[idx + W] = addsat(gbuf[idx + W], blend(c, 0, 0.5));
		}

		// hover: 커서가 어떤 궤도 근처면 그 위성을 고름(제일 가까운 궤도, 띠 안)
		int hovered = -1;
		if (haveMouse) {
			double best = hoverBand;
			for (int i = 0; i < N; i++) {
				double ox = (mouseX - cx) / planets[i].rx, oy = (mouseY - cy) / planets[i].ry;
				double rn = sqrt(ox * ox + oy * oy); if (rn < 1e-6) continue;
				double dpx = mouseX - (cx + planets[i].rx * ox / rn);   // 커서 방향의 궤도점까지 거리
				double dpy = mouseY - (cy + planets[i].ry * oy / rn);
				double dd = sqrt(dpx * dpx + dpy * dpy);
				if (dd < best) { best = dd; hovered = i; }
			}
		}

		// 행성 상태 갱신 + 깊이 계산 (궤도 링은 아래 레이어 순서에서 호로 그림)
		for (int i = 0; i < N; i++) {
			Planet& p = planets[i];
			if (i == hovered) {                              // 커서 각도로 이징(공전 멈춤)
				double tt = atan2((mouseY - cy) / p.ry, (mouseX - cx) / p.rx);
				double dlt = tt - p.theta;
				dlt -= 2 * MATH_PI * round(dlt / (2 * MATH_PI));   // [-π,π]로 감기
				p.theta += hoverEase * dlt;
			} else {
				p.theta += p.omega;
			}
			while (p.theta > MATH_PI * 2) p.theta -= MATH_PI * 2;
			while (p.theta < 0)           p.theta += MATH_PI * 2;
			double s = sin(p.theta), c = cos(p.theta);
			p.z = p.depthAmp * s;                        // 아래=앞=z>0
			double scale = camD / (camD - p.z);          // 원근 크기
			p.fx = cx + p.rx * c; p.fy = cy + p.ry * s; p.fr = p.base * scale;
			p.sx = (int64_t)(p.fx + 0.5); p.sy = (int64_t)(p.fy + 0.5);
			p.sr = (int64_t)(p.fr + 0.5);
		}

		// 깊이 정렬(삽입정렬)
		int order[N]; for (int i = 0; i < N; i++) order[i] = i;
		for (int i = 1; i < N; i++) {
			int v = order[i]; double zv = planets[v].z; int j = i - 1;
			while (j >= 0 && planets[order[j]].z > zv) { order[j + 1] = order[j]; j--; }
			order[j + 1] = v;
		}

		auto drawPlanet = [&](int i) {
			Planet& p = planets[i];
			double d = p.z / depthAmpOut;                // -1~1 근처
			double bright = 0.72 + 0.28 * ((d + 1.0) * 0.5);
			draw_icon(gbuf, W, H, p.fx, p.fy, p.fr, p.type, bright);
		};
		// 레이어(뒤→앞): 궤도 뒤호 → 뒤 행성 → 태양 → 궤도 앞호(태양 앞 가로지름) → 앞 행성
		for (int i = 0; i < N; i++)
			draw_ring_arc(gbuf, W, H, cx, cy, planets[i].rx, planets[i].ry, false, 0.26);
		for (int k = 0; k < N; k++) { int i = order[k]; if (planets[i].z < 0) drawPlanet(i); }
		draw_sun(gbuf, W, H, cx, cy, sunR);
		for (int i = 0; i < N; i++)
			draw_ring_arc(gbuf, W, H, cx, cy, planets[i].rx, planets[i].ry, true, 0.5);
		for (int k = 0; k < N; k++) { int i = order[k]; if (planets[i].z >= 0) drawPlanet(i); }

		window->draw_frame(window->rect);
		frame++;
	};

	render();
	set_timer(10);
	while (true) {
		wait_for_msg();
		msg_t msg;
		uint64_t result = receive_msg(&msg);
		while (result == 0) {
			if (msg.type == MSG_TIMER_EXPIRED) {
				render();
				set_timer(10);
			} else if (msg.type == MSG_MOUSE_LCLICK) {
				int64_t mx = (int64_t)msg.payload.params.arg[0];
				int64_t my = (int64_t)msg.payload.params.arg[1];
				for (int i = 0; i < N; i++) {           // 행성 디스크 안을 클릭하면 실행
					int64_t dx = mx - planets[i].sx, dy = my - planets[i].sy;
					int64_t rr = planets[i].sr;
					if (dx * dx + dy * dy <= rr * rr) {
						if (fork() == 0) execv("@/myterminal.o", nullptr);
						break;
					}
				}
			} else if (msg.type == MSG_MOUSE_MOVE) {
				mouseX = (int64_t)msg.payload.params.arg[0];
				mouseY = (int64_t)msg.payload.params.arg[1];
				haveMouse = true;
			}
			result = receive_msg(&msg);
		}
	}
	delete window; free(bg);
}
