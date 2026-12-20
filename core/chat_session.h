#pragma once

// The chat server (EQMacEmu's UCS), as eqgame.exe talks to it: ChannelServerApi (@0049c3cf) over
// SOE's UdpLibrary, not the RDP library the login, world and zone connections use.
//
// The world names the server as the character enters it (OP_SetChatServer 0x8009:
// "host,port,shortname.character,key", HandleWorldMessage splits it with GetNextField), and
// CEverQuest::ChatServerConnect (@00524cae) opens a ChannelServerApi for it. Its connection:
//   - UdpLibrary's session protocol (EQMacEmu's server/common/net/reliable_stream_*.cpp is the other
//     end): OP_SessionRequest (0x00 0x01, protocol version 2, a random connect code, 512-byte
//     packets) every 5 s until OP_SessionResponse comes (the CRC length and key, the encoding), given
//     up on after 30 s; then everything but those two carries the CRC (CRC-32 over the key and the
//     packet, its low bytes big-endian), reliable data on channel 1 (0x09, fragments 0x0d, acks 0x15,
//     out-of-order acks 0x11), sends held 20 ms to go out together (0x03), a keepalive (0x06) after
//     44 s of sending nothing (14.8 s with eqclient.ini's ChatKeepAlive), and 0x05 on closing.
//     ChannelServerApi's parameters: 24 packets and 10000 bytes outstanding, 24 held out of order.
//   - The chat's own packets, a one-byte opcode (EQMacEmu's chat_opcodes.conf) and text:
//     to the server 1 (once connected: our connect type 0, "shortname.character", the key) and 2
//     (a chat command, ChannelServerApi::SendMessageA: ";join x" and the like, the ';' kept);
//     from it 1 (logged in or not), 2 (the channels we're on, "a,b,c"), 3 (a message:
//     channel, sender, text), 4 and 5 (someone joined or left a channel), 6 (a buddy's status),
//     7 (a message with data, which CEverQuest does nothing with). ChannelManager_ProcessChannelCommand
//     (@0049c6c7) reads them into the calls below.
//   - ChannelServerApi::GiveTime (@0049ccb0): once a connection has had nothing for 30 s, it's closed.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class ChatService
{
public:
	// GetStatus (@0049c632): 0 none (closed or failed), 1 logged in, 2 connecting, 3 connected but not
	// logged in.
	enum Status { None = 0, LoggedIn = 1, Connecting = 2, Connected = 3 };

	// What ProcessChannelCommand hands CEverQuest (its handler's vtable at 0x5e8d74; +0, +8, +0x14
	// and +0x18 are empty there, so only these come out).
	struct Event
	{
		enum class Type
		{
			// +4, CshOnMessage (@00524b2c): `text` in `channel` from `sender` (our server's
			// "shortname." taken off both). `index` is the channel's place on our list, or -1 the
			// server's own line (no channel), -2 a channel we aren't on, -3 a tell to someone
			// ("$name"), -4 a tell to us. `from_me`: the sender is us.
			Message,
			// +0xc and +0x10, ChatServerNotificationAdd (@0052498e) with 1 and 0: `sender` joined or left
			// `channel`, number `index` on our list (only for one we're on).
			Joined,
			Left,
		};
		Type type;
		std::string text, channel, sender;
		int index = -1;
		bool from_me = false;
	};

	// ChannelServerApi::ChannelServerApi: `player` is "shortname.character", `key` the world's mail
	// key; `keep_alive` eqclient.ini's ChatKeepAlive (a keepalive after 14.8 s rather than 44 s).
	ChatService(const std::string &host, uint16_t port, const std::string &player, const std::string &key,
		bool keep_alive);
	~ChatService(); // closeUdpConnection: 0x05 to the server if it was connected

	// HandleWorldMessage's 0x8009: OP_SetChatServer's four fields, by GetNextField (@0049ce9f), the
	// port by atoi.
	struct Server
	{
		std::string host, player, key;
		int port = 0;
	};
	static Server ParseServer(const std::string &text);

	ChatService(const ChatService &) = delete;
	ChatService &operator=(const ChatService &) = delete;

	const std::string &Host() const { return m_host; }
	uint16_t Port() const { return m_port; }
	Status GetStatus() const;

	// ChannelServerApi::GiveTime: the login once connected, the 30 s check, then the connection's
	// own work (UdpManager::GiveTime): what came, resends, the keepalive. `now_ms` any steady clock.
	void GiveTime(uint64_t now_ms, std::vector<Event> &events);
	// SendMessageA: opcode 2 and the text, only once logged in, sent at once.
	void SendChat(const std::string &text);

	// The channels we're on (opcode 2's list), in its order. ChatManager_ProcessMessage? (@0049cde1)
	// reads one by number ("" past the end); FindChannelIndexByName (@0049cdaf) any case, -1 none.
	int ChannelCount() const { return static_cast<int>(m_channels.size()); }
	std::string Channel(int index) const;
	int FindChannel(const std::string &name) const;

	// The connection's progress as text (the console client's log).
	void SetLogger(std::function<void(const std::string &)> logger) { m_log = std::move(logger); }

	struct Connection; // the UdpLibrary side

private:
	void Process(const std::vector<uint8_t> &packet, std::vector<Event> &events);
	std::string StripPrefix(const std::string &name) const;
	void Log(const std::string &line) const;

	std::string m_host;
	uint16_t m_port = 0;
	std::string m_player, m_key;
	std::string m_prefix; // "shortname." (+0x7c, +0xac its length)
	std::unique_ptr<Connection> m_connection;
	bool m_open_failed = false; // the host didn't resolve or no socket: said once
	bool m_login_sent = false; // +0x15
	bool m_logged_in = false;  // +0x14
	uint64_t m_checked_ms = 0; // +0xb0: the last 30 s check
	std::vector<std::string> m_channels;
	std::function<void(const std::string &)> m_log;
};
