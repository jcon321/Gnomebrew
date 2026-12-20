// The chat server (EQMacEmu's UCS): CEverQuest's side of it. core/chat_session.* is the connection
// (ChannelServerApi over UdpLibrary); here are what CEverQuest does with it: ChatServerConnect as
// the world names the server, ChatServerGiveTime each frame in the game (the autojoin once logged
// in, the join and leave lines), CshOnMessage printing what comes, ChatServerMessage sending the chat
// commands (chat_commands.cpp's /chat, /join, /1.. and the rest).

#include "frontend.h"

#include "ini_file.h"

#include <cctype>
#include <cstdlib>

namespace
{
	std::string Lower(std::string s)
	{
		for (auto &c : s)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}
}

// CEverQuest::ChatServerConnect (@00524cae).
void FrontEnd::ChatServerConnect(const std::string &host, int port, const std::string &player, const std::string &key)
{
	if (host.empty() || port == 0)
		return;
	if (m_chat_service) {
		// Kept when it's the same server and logged in; anything else starts over.
		if (Lower(host) == Lower(m_chat_server_name) && port == m_chat_server_port &&
		    m_chat_service->GetStatus() == ChatService::LoggedIn)
			return;
		m_chat_service.reset();
	}
	m_chat_server_name = host.substr(0, 127);
	m_chat_server_port = port;
	// [Defaults] ChatKeepAlive (eqclient.ini's; ours in Gnomebrew.ini), read as it connects: not 0, a
	// keepalive after 14.8 s rather than 44.
	bool keep_alive = false;
	if (!m_config.settings_ini.empty()) {
		IniFile ini;
		if (ini.Load(m_config.settings_ini))
			keep_alive = std::atoi(ini.Get("Defaults", "ChatKeepAlive", "0").c_str()) != 0;
	}
	m_chat_service = std::make_unique<ChatService>(m_chat_server_name, static_cast<uint16_t>(port), player, key, keep_alive);
	m_chat_service->SetLogger([this](const std::string &line) { Log(line); });
	m_chat_joined = false;
}

// @00524e0e (Ghidra's CChatManager::Deactivate): from DoCharacterSelection, ~CDisplay and
// ~CEverQuest.
void FrontEnd::ChatServerDisconnect()
{
	m_chat_service.reset();
	m_chat_notice = ChatNotice();
	m_chat_joined = false;
}

// CEverQuest::ChatServerGiveTime (@00524885), from DoMainLoop.
void FrontEnd::ChatServerGiveTime()
{
	if (!m_chat_service)
		return;
	std::vector<ChatService::Event> events;
	m_chat_service->GiveTime(m_now_ms, events);
	for (const auto &event : events) {
		switch (event.type) {
		case ChatService::Event::Type::Message:
			CshOnMessage(event);
			break;
		case ChatService::Event::Type::Joined:
		case ChatService::Event::Type::Left:
			ChatServerNotificationAdd(event.type == ChatService::Event::Type::Joined, event.sender, event.channel, event.index);
			break;
		}
	}
	// The join and leave lines a second after the last.
	if (!m_chat_notice.channels.empty() && m_now_ms - m_chat_notice.ms > 1000)
		ChatServerNotificationFlush();
	// Once logged in, [Defaults] ChannelAutoJoin (/autojoin's) joined, once.
	if (m_chat_service->GetStatus() == ChatService::LoggedIn && !m_chat_joined) {
		std::string channels = "*NONE*";
		if (!m_config.settings_ini.empty()) {
			IniFile ini;
			if (ini.Load(m_config.settings_ini))
				channels = ini.Get("Defaults", "ChannelAutoJoin", "*NONE*").substr(0, 999);
		}
		if (channels != "*NONE*") {
			ChatOut("Autojoining channels...", 0x122);
			ChatServerMessage(";join " + channels);
		}
		m_chat_joined = true;
	}
}

// CEverQuest::ChatServerMessage (@00524de9).
void FrontEnd::ChatServerMessage(const std::string &text)
{
	if (!m_chat_service)
		return;
	m_chat_service->SendChat(text);
	std::vector<ChatService::Event> events;
	m_chat_service->GiveTime(m_now_ms, events);
	for (const auto &event : events) {
		if (event.type == ChatService::Event::Type::Message)
			CshOnMessage(event);
		else
			ChatServerNotificationAdd(event.type == ChatService::Event::Type::Joined, event.sender, event.channel, event.index);
	}
}

// CEverQuest::CshOnMessage (@00524b2c): a message as the chat window shows it, in 0x122 (Chat
// Channel Messages) but a channel's own lines, 0x123 + its number (0x13b + it for ours, the echo).
void FrontEnd::CshOnMessage(const ChatService::Event &event)
{
	const std::string &text = event.text, &channel = event.channel, &sender = event.sender;
	std::string line;
	int type = 0x122;
	switch (event.index) {
	case -4: { // a tell to us: its sender on the tell list, a dot in front if it has none
		if (m_friends.BeingIgnored(sender))
			return;
		AddNameToTellList(sender.find('.') == std::string::npos ? "." + sender : sender);
		line = sender + " told you, '" + text + "'";
		break;
	}
	case -3: // a tell to someone else
		line = event.from_me ? "You told " + channel + ", '" + text + "'" : sender + " told " + channel + ", '" + text + "'";
		break;
	case -2: // a channel we aren't on
		line = sender + " tells #" + channel + ", '" + text + "'";
		break;
	default:
		if (event.index >= 0) {
			type = 0x123 + event.index;
			if (!sender.empty()) {
				if (m_friends.BeingIgnored(sender))
					return;
				if (event.from_me) {
					type = 0x13b + event.index;
					line = "You tell " + channel + ":" + std::to_string(event.index + 1) + ", '" + text + "'";
				}
				else
					line = sender + " tells " + channel + ":" + std::to_string(event.index + 1) + ", '" + text + "'";
				break;
			}
		}
		line = text; // the server's own line, or one without a sender
		break;
	}
	if (line.empty())
		return;
	ChatServerNotificationFlush();
	ChatOut(line, type);
}

// CEverQuest::ChatServerNotificationAdd (@0052498e): the same person joining (or leaving) more
// channels goes on one line, up to 11; anyone or anything else prints the line first.
void FrontEnd::ChatServerNotificationAdd(bool joined, const std::string &name, const std::string &channel, int index)
{
	ChatNotice &n = m_chat_notice;
	if (n.joined != joined || Lower(n.name) != Lower(name) || n.channels.size() >= 11)
		ChatServerNotificationFlush();
	if (m_friends.BeingIgnored(name))
		return;
	n.ms = m_now_ms;
	n.name = name.substr(0, 255);
	n.joined = joined;
	n.channels.emplace_back(channel.substr(0, 47), index);
}

// CEverQuest::ChatServerNotificationFlush (@00524a34): "* <name> has entered channel a:0, b:1" in
// 0x122. The numbers are the channels' places as ProcessChannelCommand found them, from 0 (where
// CshOnMessage's count from 1).
void FrontEnd::ChatServerNotificationFlush()
{
	ChatNotice &n = m_chat_notice;
	if (n.channels.empty())
		return;
	std::string line = (n.joined ? "* " + n.name + " has entered channel " : "* " + n.name + " has left channel ");
	for (size_t i = 0; i < n.channels.size(); ++i)
		line += (i ? ", " : "") + n.channels[i].first + ":" + std::to_string(n.channels[i].second);
	n.channels.clear();
	n.name.clear();
	ChatOut(line, 0x122);
}

// do_chat (@004f6439): /chat's text (and a line typed starting with ';', and a chat channel's
// typing) to the chat server, a ';' in front when it has none.
void FrontEnd::DoChat(const std::string &args)
{
	if (args.empty()) {
		ChatOut(EqString(13065, "Usage: /chat <text>"), ChatType::Default);
		return;
	}
	std::string line = args[0] == ';' ? args : ";" + args;
	ChatServerMessage(PercentConvert(line.substr(0, 2047)));
}
