#include "time_left.h"

#include "canvas.h"
#include "sidl.h"
#include "text.h"

#include <cstdio>

void TimeLeftWindow::Make(int seconds, uint64_t now_ms)
{
	m_made = true;
	m_shown_ms = now_ms;
	m_end_ms = static_cast<uint64_t>(seconds) * 1000 + now_ms;
	m_text.clear();
	m_active = true;
}

void TimeLeftWindow::Frame(uint64_t now_ms)
{
	if (!m_active || now_ms - m_shown_ms <= 499)
		return;
	m_shown_ms = now_ms;
	int64_t left = (static_cast<int64_t>(m_end_ms) - static_cast<int64_t>(now_ms)) / 1000;
	if (left < 0)
		left = 0;
	int hours = static_cast<int>(left / 3600), minutes = static_cast<int>(left / 60 % 60), secs = static_cast<int>(left % 60);
	char buf[32];
	std::snprintf(buf, sizeof buf, "%d:%02d:%02d", hours, minutes, secs);
	m_text = buf;
	if (hours < 1 && minutes < 30)
		m_color = minutes < 1 ? 0xff0000 : 0xffff00;
	else
		m_color = 0x00ff00;
}

void TimeLeftWindow::Draw(Canvas &canvas, TextRenderer &text) const
{
	if (!m_active || m_text.empty())
		return;
	int height = SidlFontHeight(6), weight = SidlFontWeight(6);
	TextSize size = text.Measure(m_text, height, weight);
	text.Draw(canvas, 640 - size.w, 0, m_text, height, m_color, weight);
}
