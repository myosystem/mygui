#include <myos>
#include <unistd.h>
#include <sched.h>
#include <stdio.h>
#include <math.h>
#include <vector>
struct Planet {
	double theta = 0;
	double omega = 0.01;
	int64_t sat_r = 30;
};
int main() {
	Ginfo screen;
	get_ginfo(&screen);
	Window* window = new Window({0,0,screen.width, screen.height},WINDOW_NOHEADER | WINDOW_NOBORDER,WINDOW_EX_GUI);
	WinDraw* draw = new WinDraw(window);
	std::vector<Planet> planets;
	planets.push_back(Planet());
	planets.push_back(Planet());
	planets.push_back(Planet());
	planets.push_back(Planet());
	planets.push_back(Planet());
	for (int y = 0; y < screen.height; y++) {
		for (int x = 0; x < screen.width; x++) {
			((uint32_t*)window->gbuf)[y * window->rect.width + x] = 0;
		}
	}
	draw->line_ellipse(0, 0, window->rect.width - 1, window->rect.height - 1, 0xFFFFFF, 5);
	window->draw_frame(window->rect);
	set_timer(10);
	while (true) {
		wait_for_msg();
		msg_t msg;
		uint64_t result = receive_msg(&msg);
		while (result == 0) {
			if (msg.type == MSG_TIMER_EXPIRED) {
				int64_t cx = window->rect.width / 2;
				int64_t cy = window->rect.height / 2;
				int N = (int)planets.size();

				// 배경 클리어 (전체)
				for (int64_t y = 0; y < (int64_t)window->rect.height; y++)
					for (int64_t x = 0; x < (int64_t)window->rect.width; x++)
						((uint32_t*)window->gbuf)[y * window->rect.width + x] = 0;

				if (N > 0) {
					int64_t margin = 24;                             // 가장자리 여유(위성 디스크 안 잘리게)
					int64_t maxRx = window->rect.width / 2 - margin;
					int64_t maxRy = window->rect.height / 2 - margin;

					for (int i = 0; i < N; i++) {
						Planet& p = planets[i];

						int64_t rx = maxRx * (i + 1) / N;     // 이미 있는 1/N 반경
						int64_t ry = maxRy * (i + 1) / N;
						double omega = 50 / (rx * sqrt((double)rx));   // = K·rx^(-1.5), 안쪽 빠름
						p.theta += omega;
						if (p.theta > MATH_PI * 2) p.theta -= MATH_PI * 2;

						// 위성 위치
						int64_t px = cx + (int64_t)(rx * cos(p.theta));
						int64_t py = cy + (int64_t)(ry * sin(p.theta));

						// 궤도 링
						draw->line_ellipse(cx - rx, cy - ry, rx * 2, ry * 2, 0x444444, 1);
						// 위성 디스크
						int64_t r = p.sat_r;
						draw->fill_ellipse(px - r, py - r, r * 2, r * 2, 0xFFFFFF, 0xFF0000);
					}
				}

				window->draw_frame(window->rect);
				set_timer(10);
			}
			if (msg.type == MSG_MOUSE_LCLICK) {
				if (fork() == 0) {
					execv("@/myterminal.o", nullptr);
				}
			}
			result = receive_msg(&msg);
		}
	}
	delete draw;
	delete window;
}