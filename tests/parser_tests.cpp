// parser_tests: the file and data parsers against hand-made inputs (no EQ install needed), and,
// when MYCLIENT_EQDIR names one, against the real files too. Run by ctest (CMakeLists.txt) or on
// its own; a failed check prints where and the run ends non-zero.

#include "bot_connection.h"
#include "party.h"
#include "bot_groups.h"
#include "bots_window.h"
#include "bot_runner.h"
#include "brain.h"
#include "new_bot.h"
#include "raid.h"
#include "healing.h"
#include "trail.h"
#include "walk.h"
#include "flank.h"
#include "strikes.h"
#include "zone_routes.h"
#include "bitmap.h"
#include "block_compress.h"
#include "dds.h"
#include "des.h"
#include "eqstr.h"
#include "eqtext.h"
#include "font_text.h"
#include "inflate.h"
#include "load_stats.h"
#include "ini_file.h"
#include "packet_log.h"
#include "pfs.h"
#include "held_cursor.h"
#include "game_values.h"
#include "item_display.h"
#include "item_info.h"
#include "spell_texts.h"
#include "spell_book.h"
#include "spell_file.h"
#include "textures.h"
#include "tga.h"
#include "widgets.h"
#include "wld.h"
#include "xml.h"
#include "zone_names.h"
#include "zone_regions.h"
#include "zone_session.h"
#include "pet_window.h"
#include "pvp_rules.h"
#include "vehicle.h"
#include "day_light.h"
#include "zone_doors.h"
#include "zone_scene.h"
#include "character_model.h"
#include "spell_effects.h"
#include "name_sprites.h"
#include "player_movement.h"
#include "window_manager.h"
#include "animations.h"
#include "skeleton.h"
#include "setup_panel.h"
#include "settings_file.h"
#include "login_guard.h"
#ifdef GNOMEBREW_SINGLE_PLAYER
#include "json.h"
#include "launcher.h"
#include "pins.h"
#include "sha256.h"
#include "spawn_names.h"
#include "stml.h"
#include "quest_journal.h"
#include "window_children.h"
#include "edit_box.h"
#include "zip_reader.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace
{
	int g_failures = 0;
	int g_checks = 0;

#define CHECK(condition)                                                                                         \
	do {                                                                                                         \
		++g_checks;                                                                                              \
		if (!(condition)) {                                                                                      \
			++g_failures;                                                                                        \
			printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);                                     \
		}                                                                                                        \
	} while (0)

	struct Test
	{
		const char *name;
		std::function<void()> run;
	};

	std::vector<Test> &Tests()
	{
		static std::vector<Test> tests;
		return tests;
	}

	struct Register
	{
		Register(const char *name, std::function<void()> run) { Tests().push_back({name, std::move(run)}); }
	};

#define TEST(name)                                                                                               \
	void name();                                                                                                 \
	Register register_##name(#name, name);                                                                       \
	void name()

	// A scratch folder for the files a test writes, gone when the run ends.
	std::filesystem::path TempDir()
	{
		static std::filesystem::path dir = [] {
			auto d = std::filesystem::temp_directory_path() / ("my-client-tests-" + std::to_string(std::rand()));
			std::filesystem::create_directories(d);
			return d;
		}();
		return dir;
	}

	std::string WriteTemp(const std::string &name, const std::string &bytes)
	{
		std::string path = (TempDir() / name).string();
		std::ofstream(path, std::ios::binary) << bytes;
		return path;
	}

	std::string Bytes(const std::vector<uint8_t> &v) { return std::string(v.begin(), v.end()); }

	void PutU16(std::vector<uint8_t> &v, uint16_t x)
	{
		v.push_back(static_cast<uint8_t>(x));
		v.push_back(static_cast<uint8_t>(x >> 8));
	}

	void PutU32(std::vector<uint8_t> &v, uint32_t x)
	{
		for (int i = 0; i < 4; ++i)
			v.push_back(static_cast<uint8_t>(x >> (8 * i)));
	}

	uint32_t Adler32(const std::vector<uint8_t> &data)
	{
		uint32_t a = 1, b = 0;
		for (uint8_t c : data) {
			a = (a + c) % 65521;
			b = (b + a) % 65521;
		}
		return (b << 16) | a;
	}

	// A zlib stream of stored (uncompressed) deflate blocks, at most `block` bytes each.
	std::vector<uint8_t> ZlibStored(const std::vector<uint8_t> &data, size_t block = 65535)
	{
		std::vector<uint8_t> out{0x78, 0x01};
		size_t pos = 0;
		do {
			size_t n = std::min(block, data.size() - pos);
			out.push_back(pos + n == data.size() ? 1 : 0);
			PutU16(out, static_cast<uint16_t>(n));
			PutU16(out, static_cast<uint16_t>(~n));
			out.insert(out.end(), data.begin() + static_cast<long>(pos), data.begin() + static_cast<long>(pos + n));
			pos += n;
		} while (pos < data.size());
		uint32_t adler = Adler32(data);
		for (int i = 3; i >= 0; --i)
			out.push_back(static_cast<uint8_t>(adler >> (8 * i)));
		return out;
	}

	// A PFS archive (s3d) of `files`, each file's data in blocks of stored deflate.
	std::vector<uint8_t> MakePfs(const std::vector<std::pair<std::string, std::vector<uint8_t>>> &files)
	{
		std::vector<uint8_t> out(12, 0);
		std::memcpy(out.data() + 4, "PFS ", 4);
		out[8] = 0x00;
		out[9] = 0x00;
		out[10] = 0x02;
		out[11] = 0x00;
		auto add_entry = [&out](const std::vector<uint8_t> &data, size_t block) {
			uint32_t offset = static_cast<uint32_t>(out.size());
			size_t pos = 0;
			do {
				size_t n = std::min(block, data.size() - pos);
				std::vector<uint8_t> piece(data.begin() + static_cast<long>(pos), data.begin() + static_cast<long>(pos + n));
				std::vector<uint8_t> packed = ZlibStored(piece);
				PutU32(out, static_cast<uint32_t>(packed.size()));
				PutU32(out, static_cast<uint32_t>(n));
				out.insert(out.end(), packed.begin(), packed.end());
				pos += n;
			} while (pos < data.size());
			return offset;
		};
		struct Dir
		{
			uint32_t crc, offset, size;
		};
		std::vector<Dir> dir;
		uint32_t crc = 0x1000;
		for (const auto &[name, data] : files)
			dir.push_back({crc++, add_entry(data, 7), static_cast<uint32_t>(data.size())}); // small blocks: several each
		std::vector<uint8_t> names;
		PutU32(names, static_cast<uint32_t>(files.size()));
		for (const auto &[name, data] : files) {
			PutU32(names, static_cast<uint32_t>(name.size() + 1));
			names.insert(names.end(), name.begin(), name.end());
			names.push_back(0);
		}
		dir.push_back({0x61580AC9, add_entry(names, 4096), static_cast<uint32_t>(names.size())});
		uint32_t dir_offset = static_cast<uint32_t>(out.size());
		PutU32(out, static_cast<uint32_t>(dir.size()));
		for (const Dir &d : dir) {
			PutU32(out, d.crc);
			PutU32(out, d.offset);
			PutU32(out, d.size);
		}
		for (int i = 0; i < 4; ++i)
			out[i] = static_cast<uint8_t>(dir_offset >> (8 * i));
		return out;
	}

	std::vector<uint8_t> Text(const char *s) { return std::vector<uint8_t>(s, s + std::strlen(s)); }
}

TEST(IniFileReadsAndKeepsComments)
{
	std::string path = WriteTemp("test.ini", "; a comment\r\n[Display]\r\nWidth=1920\r\n; height next\r\nHeight = 1080\r\n"
	                                         "Flag=TRUE\r\n\r\n[Sound]\r\nSound=0\r\n");
	IniFile ini;
	CHECK(ini.Load(path));
	CHECK(ini.GetInt("Display", "Width", 0) == 1920);
	CHECK(ini.GetInt("display", "height", 0) == 1080); // sections and keys ignore case, values are trimmed
	CHECK(ini.GetBool("Display", "Flag", false));
	CHECK(!ini.GetBool("Sound", "Sound", true));
	CHECK(ini.Get("Display", "Missing", "x") == "x");
	CHECK(!ini.Has("Nowhere", "Width"));
	ini.SetInt("Display", "Width", 800);
	ini.Set("New", "Key", "value");
	CHECK(ini.Save(path));
	IniFile again;
	CHECK(again.Load(path));
	CHECK(again.GetInt("Display", "Width", 0) == 800);
	CHECK(again.Get("New", "Key") == "value");
	std::ifstream file(path, std::ios::binary);
	std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	CHECK(text.find("; height next") != std::string::npos);
	CHECK(text.find("; a comment") != std::string::npos);
}

TEST(XmlParsesSidl)
{
	std::string error;
	auto root = ParseXml("<?xml version=\"1.0\"?>\n<!-- c -->\n<XML ID=\"EQInterfaceDefinitionLanguage\">"
	                     "<Button item=\"OK\"><Text>A &amp; B &lt;C&gt;</Text><X>12</X><On>true</On></Button>"
	                     "<Button item=\"No\"/></XML>",
		error);
	CHECK(root != nullptr);
	if (!root)
		return;
	CHECK(root->name == "XML");
	CHECK(root->Attribute("ID") == "EQInterfaceDefinitionLanguage");
	auto buttons = root->Children("Button");
	CHECK(buttons.size() == 2);
	if (buttons.size() == 2) {
		CHECK(buttons[0]->Attribute("item") == "OK");
		CHECK(buttons[0]->ChildText("Text") == "A & B <C>");
		CHECK(buttons[0]->ChildInt("X", 0) == 12);
		CHECK(buttons[0]->ChildBool("On", false));
		CHECK(buttons[1]->children.empty());
	}
	std::string bad_error;
	CHECK(ParseXml("<a><b></a>", bad_error) == nullptr);
	CHECK(!bad_error.empty());
}

TEST(InflateStoredFixedAndDynamic)
{
	std::vector<uint8_t> data = Text("stored blocks, split in pieces");
	std::vector<uint8_t> out;
	std::vector<uint8_t> stored = ZlibStored(data, 5);
	CHECK(Inflate::Zlib(stored.data(), stored.size(), out) && out == data);

	// zlib.compress(b"Hello, Norrath! " * 3 (less the last space), 9): fixed Huffman codes.
	const uint8_t fixed[] = {0x78, 0xda, 0xf3, 0x48, 0xcd, 0xc9, 0xc9, 0xd7, 0x51, 0xf0, 0xcb, 0x2f, 0x2a, 0x4a, 0x2c,
		0xc9, 0x50, 0x54, 0xf0, 0xc0, 0xcf, 0x07, 0x00, 0x80, 0x53, 0x0f, 0xfe};
	out.clear();
	CHECK(Inflate::Zlib(fixed, sizeof(fixed), out));
	CHECK(Bytes(out) == "Hello, Norrath! Hello, Norrath! Hello, Norrath!");

	// zlib.compress of 120 race names (below), level 9: one dynamic Huffman block.
	const uint8_t dynamic[] = {0x78, 0xda, 0xed, 0x8d, 0xd1, 0x09, 0x80, 0x30, 0x0c, 0x05, 0x57, 0x79, 0xab, 0x45, 0x9a,
		0xa6, 0xc1, 0xd8, 0x40, 0x5a, 0xed, 0xfa, 0x8a, 0x14, 0x74, 0x88, 0xc2, 0xfd, 0x1d, 0xdc, 0x49, 0xf5, 0x83, 0x71,
		0x51, 0x41, 0x2b, 0x1a, 0x28, 0x64, 0xd9, 0xb4, 0x0a, 0x7a, 0xb8, 0x19, 0x86, 0x7b, 0x02, 0x5b, 0x86, 0xee, 0x8d,
		0x7e, 0x36, 0x0d, 0x8a, 0x8c, 0x8d, 0xe2, 0x41, 0xa9, 0x4e, 0xed, 0x12, 0x0c, 0x79, 0x83, 0x9f, 0xe2, 0x38, 0x93,
		0x76, 0x9e, 0x41, 0x59, 0xbb, 0xb5, 0x5b, 0x3b, 0xbb, 0x01, 0xd0, 0x94, 0x49, 0xf0};
	const char *words[] = {"gnome", "dwarf", "troll", "ogre", "halfling", "erudite", "iksar", "vah shir", "barbarian",
		"wood elf"};
	std::string expected;
	for (int i = 0; i < 120; ++i)
		expected += (i ? " " : "") + std::string(words[(i * 7 + i / 3) % 10]);
	out.clear();
	CHECK(Inflate::Zlib(dynamic, sizeof(dynamic), out));
	CHECK(Bytes(out) == expected);

	// Cut short, or a reserved block type: refused, not read past the end.
	out.clear();
	CHECK(!Inflate::Zlib(dynamic, 20, out));
	std::vector<uint8_t> reserved{0x78, 0x01, 0x07, 0x00};
	out.clear();
	CHECK(!Inflate::Zlib(reserved.data(), reserved.size(), out));
}

TEST(PfsArchiveReadsFiles)
{
	std::vector<uint8_t> big;
	for (int i = 0; i < 100; ++i)
		big.push_back(static_cast<uint8_t>(i * 3));
	std::vector<uint8_t> archive = MakePfs({{"Zone.WLD", Text("world data")}, {"texture.bmp", big}});
	std::string path = WriteTemp("test.s3d", Bytes(archive));
	for (bool lazy : {false, true}) {
		PfsArchive pfs;
		CHECK(pfs.Open(path, lazy));
		CHECK(pfs.Contains("zone.wld") && pfs.Contains("TEXTURE.BMP"));
		CHECK(!pfs.Contains("missing.bmp"));
		CHECK(pfs.Names().size() == 2);
		std::vector<uint8_t> out;
		CHECK(pfs.Read("ZONE.wld", out) && Bytes(out) == "world data");
		CHECK(pfs.Read("texture.bmp", out) && out == big);
	}
	// Cut off inside the directory: no archive.
	archive.resize(archive.size() - 6);
	PfsArchive cut;
	CHECK(!cut.Open(WriteTemp("cut.s3d", Bytes(archive))));
	PfsArchive none;
	CHECK(!none.Open((TempDir() / "nothing.s3d").string()));
}

TEST(BmpDecodes)
{
	// 2x2, 8-bit with a palette of 2, bottom-up: index 0 the top-left, index 1 the rest.
	std::vector<uint8_t> b{'B', 'M'};
	PutU32(b, 0); // size (not read)
	PutU32(b, 0);
	PutU32(b, 14 + 40 + 2 * 4); // pixels' offset
	PutU32(b, 40);
	PutU32(b, 2);
	PutU32(b, 2);
	PutU16(b, 1);
	PutU16(b, 8);
	PutU32(b, 0);
	PutU32(b, 0);
	PutU32(b, 0);
	PutU32(b, 0);
	PutU32(b, 2); // colors used
	PutU32(b, 0);
	PutU32(b, 0x00ff00ff); // index 0: magenta (B, G, R, 0)
	PutU32(b, 0x00336699); // index 1
	for (uint8_t row : {1, 0}) { // the bottom row first
		b.push_back(row == 0 ? 0 : 1);
		b.push_back(1);
		b.push_back(0);
		b.push_back(0); // rows padded to 4 bytes
	}
	Image image;
	CHECK(DecodeBmp(b, image));
	CHECK(image.width == 2 && image.height == 2);
	if (image.pixels.size() == 4) {
		CHECK((image.At(0, 0) & 0xffffff) == 0xff00ff);
		CHECK((image.At(1, 0) & 0xffffff) == 0x336699);
		CHECK((image.At(0, 1) & 0xffffff) == 0x336699);
		CHECK(!image.has_alpha);
	}
	Image keyed;
	CHECK(DecodeBmp(b, keyed, true));
	if (keyed.pixels.size() == 4) {
		CHECK((keyed.At(0, 0) >> 24) == 0); // palette index 0 masked
		CHECK((keyed.At(1, 0) >> 24) == 0xff);
		CHECK(keyed.has_alpha);
	}
	std::vector<uint8_t> truncated(b.begin(), b.begin() + 60);
	CHECK(!DecodeBmp(truncated, image));
}

TEST(BlockCompressRoundTrips)
{
	// A 8x4 level: a flat block, and a gradient of four evenly spaced colors (what a block's
	// palette holds) with a masked (0/255) alpha. BC1 keeps the flat color to its 565 precision
	// and the gradient close; BC3 keeps a binary alpha exactly.
	std::vector<uint32_t> texels(8 * 4);
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 8; ++x) {
			uint32_t t = static_cast<uint32_t>(x - 4) * 45;
			texels[static_cast<size_t>(y) * 8 + x] =
				x < 4 ? 0xff336699u : ((x + y) % 3 ? 0xff000000u : 0u) | (40 + t) << 16 | (200 - t) << 8 | 0x80u;
		}
	auto close = [](uint32_t a, uint32_t b, int tolerance) {
		for (int s = 0; s < 24; s += 8)
			if (std::abs(static_cast<int>((a >> s) & 0xff) - static_cast<int>((b >> s) & 0xff)) > tolerance)
				return false;
		return true;
	};
	for (block_compress::Format format : {block_compress::Format::BC1, block_compress::Format::BC3}) {
		std::vector<uint8_t> blocks = block_compress::Compress(texels.data(), 8, 4, format);
		int bytes = block_compress::BlockBytes(format);
		CHECK(blocks.size() == static_cast<size_t>(2 * bytes));
		uint32_t out[2][16];
		for (int b = 0; b < 2; ++b)
			DecodeDxtBlock(format == block_compress::Format::BC1 ? 1 : 5, blocks.data() + b * bytes, out[b]);
		bool flat = true, gradient = true, alpha = true;
		for (int i = 0; i < 16; ++i) {
			uint32_t want = texels[static_cast<size_t>(i / 4) * 8 + 4 + i % 4];
			flat = flat && close(out[0][i], 0xff336699u, 4) && (out[0][i] >> 24) == 0xff;
			gradient = gradient && close(out[1][i], want, 12);
			if (format == block_compress::Format::BC3)
				alpha = alpha && (out[1][i] >> 24) == (want >> 24);
		}
		CHECK(flat);
		CHECK(gradient);
		CHECK(alpha);
	}
	// A level smaller than a block (a mip's 2x1): one block, its edge texels repeated.
	uint32_t tiny[2] = {0xffff0000u, 0xff0000ffu};
	std::vector<uint8_t> one = block_compress::Compress(tiny, 2, 1, block_compress::Format::BC1);
	uint32_t out[16];
	CHECK(one.size() == 8);
	DecodeDxtBlock(1, one.data(), out);
	CHECK(close(out[0], tiny[0], 8) && close(out[1], tiny[1], 8) && close(out[3], tiny[1], 8));
}

TEST(TgaDecodesRawAndRle)
{
	auto header = [](uint8_t type, int bpp, bool top_down) {
		std::vector<uint8_t> h(18, 0);
		h[2] = type;
		h[12] = 2;
		h[14] = 2;
		h[16] = static_cast<uint8_t>(bpp);
		h[17] = top_down ? 0x20 : 0;
		return h;
	};
	// Raw, 32-bit, top-down: BGRA.
	std::vector<uint8_t> raw = header(2, 32, true);
	for (uint32_t p : {0x80112233u, 0xff445566u, 0xff778899u, 0x00aabbccu}) {
		raw.push_back(p & 0xff);
		raw.push_back((p >> 8) & 0xff);
		raw.push_back((p >> 16) & 0xff);
		raw.push_back(p >> 24);
	}
	Image image;
	CHECK(DecodeTga(raw, image));
	CHECK(image.width == 2 && image.height == 2 && image.pixels.size() == 4);
	if (image.pixels.size() == 4) {
		CHECK(image.At(0, 0) == 0x80112233u);
		CHECK(image.At(1, 1) == 0x00aabbccu);
		CHECK(image.has_alpha);
	}
	// RLE, 24-bit, bottom-up: a run of 3 then one raw pixel.
	std::vector<uint8_t> rle = header(10, 24, false);
	rle.insert(rle.end(), {0x82, 0x01, 0x02, 0x03, 0x00, 0x0a, 0x0b, 0x0c});
	CHECK(DecodeTga(rle, image));
	if (image.pixels.size() == 4) {
		CHECK(image.At(0, 1) == 0xff030201u); // the file's first row is the bottom one
		CHECK(image.At(1, 0) == 0xff0c0b0au);
		CHECK(!image.has_alpha);
	}
	std::vector<uint8_t> overrun = header(10, 24, false);
	overrun.insert(overrun.end(), {0x85, 0x01, 0x02, 0x03}); // 6 pixels into 4
	CHECK(!DecodeTga(overrun, image));
	CHECK(!DecodeTga(header(1, 8, false), image)); // color-mapped: not ours
}

TEST(DesKnownAnswer)
{
	CHECK(Des::SelfTest());
	// The classic example: key 133457799BBCDFF1, 0123456789ABCDEF -> 85E813540F0AB405 (one CBC block
	// with a zero IV is the plain block cipher).
	const uint8_t key[8] = {0x13, 0x34, 0x57, 0x79, 0x9b, 0xbc, 0xdf, 0xf1};
	const uint8_t iv[8] = {};
	const uint8_t plain[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
	const uint8_t cipher[8] = {0x85, 0xe8, 0x13, 0x54, 0x0f, 0x0a, 0xb4, 0x05};
	uint8_t out[8], back[8];
	Des::CbcEncrypt(key, iv, plain, out, 8);
	CHECK(std::memcmp(out, cipher, 8) == 0);
	Des::CbcDecrypt(key, iv, out, back, 8);
	CHECK(std::memcmp(back, plain, 8) == 0);
}

TEST(EqStrFormatsArguments)
{
	std::string path = WriteTemp("eqstr_en.txt", "EQST0002\r\n0 4\r\n100 %1 hits %2 for %3 points.\r\n"
	                                             "101 You have %T1.\r\n102 lost\r\n103 100%% sure, see %#102\r\n");
	EqStr eqstr;
	CHECK(eqstr.Load(path));
	CHECK(eqstr.Has(100) && !eqstr.Has(99));
	CHECK(eqstr.Format(100, {"A gnoll", "you", "5"}) == "A gnoll hits you for 5 points.");
	CHECK(eqstr.Format(101, {"102"}) == "You have lost.");
	CHECK(eqstr.Format(103, {}) == "100% sure, see lost");
	CHECK(eqstr.Format(99, {"x"}) == "[string 99] x");
}

// %Rn (GrammarRulesClass), arguments within arguments, and a string within itself.
TEST(EqStrGrammarRules)
{
	std::string path = WriteTemp("eqstr_rules.txt", "EQST0002\r\n0 11\r\n1 %R1(apple) apple, %R1(pear) pear.\r\n"
	                                               "2 %R2(hill)|%R2(Pear)\r\n3 %R3(apple|a|an) apple, %R3(pear|a|an) pear.\r\n"
	                                               "4 1 %R4(1|cat|cats), %R4(one|cat|cats), 2 %R4(2|cat|cats).\r\n"
	                                               "5 You see %R1(%1) %1.\r\n6 a %#6 b\r\n7 [%1]\r\n8 x\r\n9 %R1(5)\r\n"
	                                               "10 %R and 5% of it %t%0.\r\n2302 Bad syntax in grammar rule %1\r\n");
	EqStr eqstr;
	CHECK(eqstr.Load(path));
	CHECK(eqstr.Format(1, {}) == "an apple, a pear.");
	CHECK(eqstr.Format(2, {}) == "An|A"); // an h is a vowel to it
	CHECK(eqstr.Format(3, {}) == "an apple, a pear.");
	CHECK(eqstr.Format(4, {}) == "1 cats, cat, 2 cats."); // only the word "one" is one
	CHECK(eqstr.Format(5, {"orc"}) == "You see an orc." && eqstr.Format(5, {"gnoll"}) == "You see a gnoll.");
	CHECK(eqstr.Format(6, {}) == ""); // within itself: the whole line goes
	CHECK(eqstr.Format(7, {"%#8"}) == "[x]" && eqstr.Format(7, {"%1"}) == "" && eqstr.Format(7, {"100%"}) == "[100%]");
	CHECK(eqstr.Format(9, {}) == "Bad syntax in grammar rule 1");
	CHECK(eqstr.Format(10, {}) == "%R and 5% of it %t.");
}

TEST(SpawnNamesAreCleaned)
{
	CHECK(TrimName("a_rat's_corpse12") == "a rat's corpse" && StripName("a_rat's_corpse12") == "a rat");
	CHECK(TrimName("#Lord_Nagafen000") == "Lord Nagafen");
	CHECK(TrimName("Bob`s_familer003") == "Bob`s familiar" && StripName("Bob`s_familer003") == "Bob`s familiar");
	CHECK(TrimName("Bob`s_warder") == "Bob`s warder" && TrimName("`s_familer") == "`s familer");
}

namespace
{
	// Every character 10 wide.
	struct TestText : TextRenderer
	{
		TextSize Measure(const std::string &s, int height, int) override { return {static_cast<int>(s.size()) * 10, height}; }
		void Draw(Canvas &, int, int, const std::string &, int, uint32_t, int) override {}
		void DrawWrapped(Canvas &, const Rect &, const std::string &, int, uint32_t, int) override {}
	};
	std::string Rows(const Stml::Block &block)
	{
		std::string out;
		for (const Stml::Line &line : block.lines) {
			for (const Stml::Run &run : line.runs)
				out += run.table >= 0 ? "[table]" : run.text;
			out += "|";
		}
		return out;
	}
}

TEST(StmlIsLaidOutAsCStmlWnd)
{
	TestText text;
	auto layout = [&](const std::string &stml, int width = 1000) { return Stml::Layout(stml, 0xffffff, 3, width, text); };
	// Whitespace run together, none at a line's start; lines 2 apart, 15 high.
	Stml::Document d = layout("  one \n two<BR>  three<p>");
	CHECK(Rows(d.body) == "one two|three|" && d.body.lines[1].top == 17 && d.body.height == 32);
	// Entities; an unknown one and an unknown tag as they're written.
	CHECK(Rows(layout("a &lt;b&GT; &amp;&quot;&pct;&nbsp;&nbsp;c &foo; <i>d</i> <br/>").body) == "a <b> &\"%  c &foo; <i>d <br/>|");
	// Colors: hex, names, an unknown one; fonts.
	d = layout("a<c \"#ff8000\">b<c \"Teal\">c</c>d</c>e<font color=\"red\">f</font><f \"1\">g</f><c \"nope\">h");
	std::vector<uint32_t> colors;
	for (const Stml::Run &run : d.body.lines[0].runs)
		colors.push_back(run.color);
	CHECK((colors == std::vector<uint32_t>{0xffffff, 0xff8000, 0x008080, 0xff8000, 0xffffff, 0xff0000, 0xffffff, 0}));
	CHECK(d.body.lines[0].runs[6].font == 0 && d.body.lines[0].runs[7].font == 3);
	// Wrapping: back at the last space, and a word too long for a line cut where it is.
	CHECK(Rows(layout("aaa bbb ccc", 65).body) == "aaa |bbb |ccc|");
	CHECK(Rows(layout("abcdefghij", 45).body) == "abcd|efgh|ij|");
	CHECK(Rows(layout("a", 5).body) == "a|" && Rows(layout("a", 3).body).empty());
	// <BODY> clears what's before it and sets the colors; <HEAD>'s title.
	std::string page = "<html><head><title>A Page</title></head><body text=\"lime\" link=\"#010203\" mlink=\"navy\">hi";
	d = layout(page);
	CHECK(Rows(d.body) == "hi|" && d.body.lines[0].runs[0].color == 0x00ff00 && d.link_color == 0x010203 && d.mlink_color == 0x000080);
	CHECK(Stml::Title(page) == "A Page" && Stml::Title("<title>x</title>").empty());
	CHECK(d.background.empty() && layout("<body BackGround=\"Note01.tga\" text=\"red\">a").background == "Note01.tga");
	// Links.
	d = layout("<a href=\"file:///help/Main.html\" target=\"_blank\">p</a><a wndnotify=\"27,ab\">n</a><a sovreport=\"x\">s</a><a href=\"http://x\">h</a>.");
	CHECK(d.links.size() == 4);
	CHECK(d.links[0].action == Stml::Link::Action::Page && d.links[0].value == "help/Main.html" && d.links[0].blank);
	CHECK(d.links[1].action == Stml::Link::Action::Notify && d.links[1].value == "27,ab" && !d.links[1].blank);
	CHECK(d.links[2].action == Stml::Link::Action::SovReport && d.links[3].action == Stml::Link::Action::None);
	CHECK(d.body.lines[0].runs.back().link == -1);
}

TEST(StmlTables)
{
	TestText text;
	Stml::Document d = Stml::Layout("x<table border=\"1\"><tr><td>aa</td><th>b<br>b</th></tr> <tr><td>c</td><td><c \"red\">dddd</c></td></tr></table>y",
		0xffffff, 3, 1000, text);
	CHECK(Rows(d.body) == "x|[table]|y|" && d.tables.size() == 1);
	// Columns 20 + 8 and 40 + 8; rows 32 + 2 and 15 + 2.
	const Stml::Table &t = d.tables[0];
	CHECK(t.cells.size() == 4 && t.width == 76 && t.height == 51);
	CHECK(t.cells[3].x == 28 && t.cells[3].y == 34 && t.cells[3].block.lines[0].runs[0].color == 0xff0000);
	CHECK(d.body.lines[1].top == 17 && d.body.lines[1].bottom == 68 && d.body.lines[2].top == 70);
	// A cell that spans two rows pushes the next row's first cell along.
	d = Stml::Layout("<table><tr><td rowspan=\"2\">a</td><td>b</td></tr><tr><td>c</td></tr></table>", 0xffffff, 3, 1000, text);
	const Stml::Table &s = d.tables[0];
	bool found = false;
	for (const Stml::Cell &cell : s.cells)
		if (Rows(cell.block) == "c|")
			found = cell.x == 18 && cell.y == 17;
	CHECK(found);
	CHECK(Stml::Layout("<table><tr><td rowspan=\"99999999\" colspan=\"99999999\">a", 0xffffff, 3, 1000, text).tables.size() == 1);
	CHECK(Stml::Layout("<table></table><table><td>a", 0xffffff, 3, 1000, text).tables.size() == 2);
	// A cell isn't wrapped, so the table, and the text with it, is wider than the box.
	d = Stml::Layout("aaa bbb<table><tr><td>cccccccccc</td></tr></table>", 0xffffff, 3, 65, text);
	CHECK(Rows(d.body) == "aaa |bbb|[table]|" && d.tables[0].width == 108 && d.body.width == 108);
}

// InitNewUI: a GM's EQUI_GUIDE.xml only from the skin's own folder; a skin that doesn't load falls
// back on the default one, and with that broken too nothing does.
TEST(SkinsLoadAsInitNewUI)
{
	namespace fs = std::filesystem;
	fs::path eq = TempDir() / "skins";
	auto write = [&](const char *file, const std::string &text) {
		fs::path path = eq / "uifiles" / file;
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary) << text;
	};
	auto screen = [](const std::string &item) {
		return "<?xml version=\"1.0\"?><XML><Screen item=\"" + item + "\"><ScreenID>" + item + "</ScreenID></Screen></XML>";
	};
	auto main = [](const std::string &file) { return "<?xml version=\"1.0\"?><XML><Composite><Include>" + file + "</Include></Composite></XML>"; };
	write("default/EQUI.xml", main("a.xml"));
	write("default/a.xml", screen("PlainWnd"));
	write("default/g.xml", screen("GuideWnd"));
	write("mine/EQUI_GUIDE.xml", main("g.xml"));
	write("broken/EQUI.xml", "<?xml version=\"1.0\"?><XML><Oops");
	auto has = [&](const char *skin, bool guide, const char *item, bool fell_back) {
		SidlSkin loaded;
		std::string line, error;
		return LoadSidlSkin(eq.string(), skin, loaded, line, error, guide) && loaded.definitions->Piece(item) != nullptr &&
		       loaded.fell_back == fell_back && line.empty() != fell_back;
	};
	CHECK(has("mine", false, "PlainWnd", false) && has("mine", true, "GuideWnd", false) && has("Default", true, "PlainWnd", false));
	CHECK(has("broken", false, "PlainWnd", true));
	// IsAllValid: a screen without a child its window asks for; one that isn't there asks for none.
	write("default/a.xml", screen("PlayerWindow"));
	SidlSkin bare;
	std::string bare_line, bare_error;
	CHECK(LoadSidlSkin(eq.string(), "Default", bare, bare_line, bare_error));
	CHECK((MissingWindowChildren(*bare.definitions) == std::vector<std::string>{"Could not find child PetHP in PlayerWindow"}));
	write("default/EQUI.xml", "nothing");
	SidlSkin none;
	std::string line, error;
	CHECK(!LoadSidlSkin(eq.string(), "broken", none, line, error));
}

TEST(MaskedEditBoxShowsStars)
{
	struct : TestText
	{
		std::string drawn;
		void Draw(Canvas &, int, int, const std::string &s, int, uint32_t, int) override { drawn += s; }
	} text;
	SidlPiece piece;
	SidlWindow::Control box;
	box.def = &piece;
	box.client = {0, 0, 200, 20};
	box.text = "secret";
	std::vector<uint32_t> pixels(200 * 20);
	Canvas canvas(pixels.data(), 200, 20, 200);
	EditBox::Draw(box, canvas, text, 15, 100, false, 0);
	CHECK(text.drawn == "secret");
	text.drawn.clear();
	box.masked = true;
	EditBox::Draw(box, canvas, text, 15, 100, false, 0);
	CHECK(text.drawn == "******" && box.text == "secret");
}

TEST(EqTextReadsQuotedStrings)
{
	std::string path = WriteTemp("eqtext.txt", "LOGIN_TITLE \"Log In\"\r\nWITH_ESCAPES \"Tab\\there\\n\\\"quoted\\\"\"\r\n");
	EqText text;
	CHECK(text.Load(path));
	CHECK(text.Count() == 2);
	CHECK(text.Get("LOGIN_TITLE") == "Log In");
	CHECK(text.Get(1) == "Tab\there\n\"quoted\"");
}

TEST(PacketLogRoundTrips)
{
	std::string error;
	std::string path;
	{
		PacketLogWriter writer;
		CHECK(writer.Open(TempDir().string(), "Tester", "127.0.0.1:7000", error));
		const uint8_t payload[] = {1, 2, 3, 4, 5};
		writer.Write(false, 0x4007, payload, sizeof(payload));
		writer.Write(true, 0x4110, nullptr, 0);
		path = writer.Path();
	}
	PacketLog log;
	CHECK(log.Load(path, error));
	CHECK(log.character == "Tester");
	CHECK(log.packets.size() == 2);
	if (log.packets.size() == 2) {
		CHECK(!log.packets[0].outgoing && log.packets[0].opcode == 0x4007);
		CHECK(log.packets[0].data == std::vector<uint8_t>({1, 2, 3, 4, 5}));
		CHECK(log.packets[1].outgoing && log.packets[1].opcode == 0x4110 && log.packets[1].data.empty());
	}
	PacketLog bad;
	CHECK(!bad.Load(WriteTemp("bad.eqr", "not a packet log"), error));
}

TEST(RecordingStartsWithTheWorldsGuilds)
{
	// The world's OP_GuildsList goes first in a recording, so a replay names the guilds.
	std::vector<uint8_t> packet(4 + 96 * 2, 0);
	auto entry = [&](size_t i, int32_t id, const char *name) {
		size_t o = 4 + i * 96;
		memcpy(packet.data() + o, &id, 4);
		memcpy(packet.data() + o + 4, name, strlen(name));
		uint16_t used = 1;
		memcpy(packet.data() + o + 72, &used, 2);
	};
	entry(0, 0, "Knights of Thunder");
	entry(1, 1, "Steel Warriors");
	GuildNames guilds = ParseGuildList(packet);
	CHECK(guilds.size() == 2);
	std::string dir = (TempDir() / "guild-recording").string(), path;
	{
		ZoneSession zone;
		zone.SetRecordDir(dir);
		zone.SetGuilds(guilds, packet);
		CHECK(zone.Begin("127.0.0.1", 9, "Tester"));
		path = zone.RecordingPath();
	}
	PacketLog log;
	std::string error;
	CHECK(log.Load(path, error));
	CHECK(!log.packets.empty() && !log.packets[0].outgoing && log.packets[0].opcode == 0x4192 &&
		  log.packets[0].data == packet);
	ZoneSession replay;
	CHECK(replay.BeginReplay(path, error));
	CHECK(replay.GuildName(1) == "Unknown Guild");
	std::vector<ZoneSession::Event> events;
	replay.Pump(0, events);
	CHECK(replay.GuildName(1) == "Steel Warriors");
}

TEST(Utf8DecodesAsWindowsDoes)
{
	CHECK(FontTextRenderer::Decode("A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80") == U"Aé€\U0001F600");
	CHECK(FontTextRenderer::Decode("\xff") == U"�");            // never a lead byte
	CHECK(FontTextRenderer::Decode("\xc3") == U"�");            // cut short
	CHECK(FontTextRenderer::Decode("\xc0\xaf") == U"��");  // overlong
	CHECK(FontTextRenderer::Decode("\xed\xa0\x80").size() == 3);     // a surrogate: each byte replaced
	CHECK(FontTextRenderer::Decode("") .empty());
}

// The real files, when MYCLIENT_EQDIR names an EQ install.
TEST(RealFilesWhenThere)
{
	const char *eq_dir = std::getenv("MYCLIENT_EQDIR");
	if (!eq_dir) {
		printf("  (MYCLIENT_EQDIR not set: skipped)\n");
		return;
	}
	std::string dir = eq_dir;
	{
		// A Luclin zone's DXT texture through the cache as a GPU renderer has them: block compressed
		// with its mips (no decoded levels), counted, and gone once Release says so.
		PfsArchive zone;
		CHECK(zone.Open(dir + "/dawnshroud.s3d", true));
		std::string dds;
		for (const std::string &name : zone.Names())
			if (name.size() > 4 && name.compare(name.size() - 4, 4, ".dds") == 0) {
				dds = name;
				break;
			}
		CHECK(!dds.empty());
		render::SetGpuTextures(true);
		int64_t before = load_stats::texel_bytes.load();
		{
			render::TextureCache cache;
			cache.AddArchive(&zone);
			const render::Texture *texture = cache.Get(dds, false);
			render::SetGpuTextures(false);
			CHECK(texture && texture->levels.empty() && (texture->block_format == 1 || texture->block_format == 3));
			CHECK(texture && texture->blocks.size() == static_cast<size_t>(std::max(texture->width_shift, texture->height_shift) + 1));
			CHECK(texture && texture->blocks.back().size() == static_cast<size_t>(texture->block_format == 1 ? 8 : 16));
			CHECK(load_stats::texel_bytes.load() > before);
			if (texture)
				texture->Release();
			CHECK(load_stats::texel_bytes.load() == before);
		}
		render::SetGpuTextures(false);
	}
	PfsArchive global;
	CHECK(global.Open(dir + "/global_chr.s3d", true));
	std::vector<uint8_t> data;
	CHECK(global.Read("global_chr.wld", data));
	WldFile wld;
	CHECK(wld.Load(std::move(data)));
	int meshes = 0, read = 0;
	WldMesh mesh;
	for (int i = 0; i < static_cast<int>(wld.Fragments().size()); ++i)
		if (wld.Fragments()[i].type == 0x36) {
			++meshes;
			read += wld.ReadMesh(i, mesh) ? 1 : 0;
		}
	CHECK(meshes > 0 && read == meshes);
	{
		// The Northern Desert of Ro's regions: a sphere and a PVS each (as createSphereListObject
		// reads them), each list in order, inside the zone, with the region itself in it.
		PfsArchive oasis;
		CHECK(oasis.Open(dir + "/oasis.s3d", true));
		std::vector<uint8_t> zone_data;
		CHECK(oasis.Read("oasis.wld", zone_data));
		WldFile zone_wld;
		CHECK(zone_wld.Load(std::move(zone_data)));
		WldRegionMap map;
		CHECK(zone_wld.ReadRegionMap(map) && map.regions.size() == map.region_count && map.region_count > 0);
		render::ZoneRegions regions;
		regions.Load(map);
		int sorted = 0, inside = 0, self = 0, spheres = 0;
		for (int r = 0; r < static_cast<int>(map.region_count); ++r) {
			std::vector<int> seen = regions.VisibleRegions(r);
			sorted += std::is_sorted(seen.begin(), seen.end()) ? 1 : 0;
			inside += seen.empty() || (seen.front() >= 0 && seen.back() < static_cast<int>(map.region_count)) ? 1 : 0;
			self += std::binary_search(seen.begin(), seen.end(), r) ? 1 : 0;
			render::Vec3 center;
			float radius = 0;
			spheres += regions.RegionSphere(r, center, radius) && radius > 0 ? 1 : 0;
		}
		int count = static_cast<int>(map.region_count);
		printf("  oasis: %d regions, %d in order, %d inside, %d see themselves, %d spheres\n", count, sorted, inside,
			self, spheres);
		CHECK(sorted == count && inside == count && self == count && spheres == count);
		// The Arena's: a P third in a region's type (MovePlayer's SwimmingUnknown2); Oasis has none.
		auto arenas = [&](const char *zone) {
			PfsArchive archive;
			std::vector<uint8_t> data;
			WldFile wld;
			WldRegionMap areas;
			if (!archive.Open(dir + "/" + zone + ".s3d", true) || !archive.Read(std::string(zone) + ".wld", data) ||
				!wld.Load(std::move(data)) || !wld.ReadRegionMap(areas))
				return -1;
			render::ZoneRegions in;
			in.Load(areas);
			int found = 0;
			for (int r = 0; r < static_cast<int>(areas.region_count); ++r) {
				render::Vec3 center;
				float radius = 0;
				if (in.RegionSphere(r, center, radius) && in.FeetAt(center).arena)
					++found;
			}
			return found;
		};
		int arena = arenas("arena"), dry = arenas("oasis");
		printf("  arena: %d region centers in a PvP area, oasis %d\n", arena, dry);
		CHECK(arena > 0 && dry == 0);
	}
	EqStr eqstr;
	CHECK(eqstr.Load(dir + "/eqstr_en.txt") && eqstr.Has(6682));
	CHECK(eqstr.Format(2405, {}) == "English Rule 3: an apple, a pear.");
	// The default skin has every child eqgame's windows ask for.
	SidlSkin skin;
	std::string skin_line, skin_error;
	CHECK(LoadSidlSkin(dir, "Default", skin, skin_line, skin_error) && MissingWindowChildren(*skin.definitions).empty());
	{
		// CExploreModeWnd::Activate's CXWnd::Bottom on EXW_ExploreModeWindow3 (screen coordinates):
		// to x 0 and the screen's height less its own, its labels with it (FrontEnd's move).
		SidlWindow explore;
		std::string build_error;
		CHECK(explore.Build(*skin.definitions, "ExploreModeWindow", build_error));
		SidlWindow::Control *hint = explore.Find("EXW_ExploreModeWindow3");
		CHECK(hint && hint->parent >= 0 && hint->rect.y == 420 && hint->rect.h == 40);
		if (hint && hint->parent >= 0) {
			const Rect &parent = explore.Item(hint->parent).client;
			explore.Reposition("EXW_ExploreModeWindow3", 0 - parent.x, 1080 - hint->rect.h - parent.y);
			const SidlWindow::Control *label = explore.Find("EXW_InfoLabel2");
			CHECK(hint->rect.x == 0 && hint->rect.y == 1040 && hint->rect.Bottom() == 1080);
			CHECK(label && label->rect.y > 1040 && label->rect.Bottom() <= 1080);
			const SidlWindow::Control *info = explore.Find("EXW_ExploreModeWindow2");
			CHECK(info && info->rect.y == 0); // the name's box stays at the top
		}
	}
	EqText text;
	CHECK(text.Load(dir + "/eqtext.txt") && text.Count() > 100);
	SpellFile spells;
	CHECK(spells.Load(dir + "/spells_en.txt"));
	std::ifstream xml_file(dir + "/uifiles/default/EQUI.xml", std::ios::binary);
	std::string xml((std::istreambuf_iterator<char>(xml_file)), std::istreambuf_iterator<char>());
	std::string error;
	CHECK(!xml.empty() && ParseXml(xml, error) != nullptr);
}

TEST(RegionPvsDecodes)
{
	// s3dDecodePVSForRegion's three encodings, region 3 of 40.
	auto decode = [](uint32_t encoding, std::vector<uint8_t> bytes, uint32_t count) {
		WldRegionMap map;
		map.region_count = 40;
		map.regions.resize(40);
		map.regions[3].pvs_encoding = encoding;
		map.regions[3].pvs_count = count;
		map.regions[3].pvs = std::move(bytes);
		render::ZoneRegions regions;
		regions.Load(map);
		return regions.VisibleRegions(3);
	};
	// Words: skip 2, take 3 (0xc003), skip 1 take 2 (0x4000 | 1 << 7 | 2), take 1 skip 4 (0x8000 | 1 << 7 | 4).
	CHECK((decode(1, {0x02, 0x00, 0x03, 0xc0, 0x82, 0x40, 0x84, 0x80}, 4) == std::vector<int>{2, 3, 4, 6, 7, 8}));
	// Bytes: skip 1, take 2 (0xc2), 0x3f skip 2, 0xff take 2, 0x4a skip 1 take 2, 0x91 take 2 skip 1.
	CHECK((decode(2, {0x01, 0xc2, 0x3f, 0x02, 0x00, 0xff, 0x02, 0x00, 0x4a, 0x91}, 10) ==
		std::vector<int>{1, 2, 5, 6, 8, 9, 10, 11}));
	// A plain list: the region put in among them.
	CHECK((decode(0, {0x01, 0x00, 0x05, 0x00}, 2) == std::vector<int>{1, 3, 5}));
}

TEST(RegionsTouchedByABox)
{
	// updateActorRegionCollisions: a split at x = 0, region 1 in front, 2 behind. A box across it
	// is in both, one wholly on a side in that side's only; a corner on the plane counts as front.
	WldRegionMap map;
	map.region_count = 2;
	map.regions.resize(2);
	WldRegionMap::Node split;
	split.normal = {1, 0, 0};
	split.front = 2;
	split.back = 3;
	WldRegionMap::Node front, back;
	front.region = 1;
	back.region = 2;
	map.nodes = {split, front, back};
	render::ZoneRegions regions;
	regions.Load(map);
	auto box = [&](float x0, float x1) {
		std::array<render::Vec3, 8> corners;
		for (int i = 0; i < 8; ++i)
			corners[i] = {i & 1 ? x1 : x0, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f};
		return regions.RegionsTouched(corners);
	};
	CHECK((box(-1, 1) == std::vector<int>{0, 1}));
	CHECK((box(1, 2) == std::vector<int>{0}));
	CHECK((box(-2, -1) == std::vector<int>{1}));
	CHECK((box(-2, 0) == std::vector<int>{0, 1}));
}

TEST(ZoneObjectsCarryTheirMeshBox)
{
	// Oasis' palms (type 8, GetNearestActorTag's for Illusion: Tree): placed with 0x200 and a mesh,
	// so each has its box, and its regions by the box are found.
	const char *eq_dir = std::getenv("MYCLIENT_EQDIR");
	if (!eq_dir) {
		printf("  (MYCLIENT_EQDIR not set: skipped)\n");
		return;
	}
	render::ZoneScene scene;
	std::string error;
	CHECK(scene.Load(eq_dir, "oasis", error));
	int palms = 0, boxed = 0, differ = 0;
	for (const render::ZoneObject &object : scene.Objects()) {
		if (object.type != 8)
			continue;
		++palms;
		if (!object.box)
			continue;
		++boxed;
		std::vector<int> by_box = scene.Regions().RegionsTouched(object.corners);
		std::vector<int> by_sphere = scene.Regions().RegionsTouched(object.position, object.radius * object.scale);
		CHECK(!by_box.empty());
		differ += by_box != by_sphere ? 1 : 0;
	}
	printf("  oasis: %d palms, %d with a box, %d in other regions by it than by the sphere\n", palms, boxed, differ);
	CHECK(palms > 0 && boxed == palms);
}

TEST(SetupPanelChecksItsFields)
{
	// [Login] Server as the setup panel takes it: host[:port], tidied; anything else isn't one.
	CHECK(SetupPanel::NormalizeLoginServer(" 127.0.0.1:6000 ") == "127.0.0.1:6000");
	CHECK(SetupPanel::NormalizeLoginServer("login.takproject.net") == "login.takproject.net:6000");
	CHECK(SetupPanel::NormalizeLoginServer("example.org : 06000") == "example.org:6000");
	CHECK(SetupPanel::NormalizeLoginServer("").empty());
	CHECK(SetupPanel::NormalizeLoginServer("host:0").empty());
	CHECK(SetupPanel::NormalizeLoginServer("host:70000").empty());
	CHECK(SetupPanel::NormalizeLoginServer("bad host:6000").empty());
	CHECK(SetupPanel::NormalizeLoginServer(":6000").empty());

	// The TAKP folder: eqfeart1.pak and eqtext.txt make it one.
	CHECK(!SetupPanel::CheckEqDir("").empty());
	std::filesystem::path dir = TempDir() / "takp";
	std::filesystem::create_directories(dir);
	CHECK(!SetupPanel::CheckEqDir(dir.u8string()).empty());
	std::ofstream(dir / "eqfeart1.pak") << "x";
	CHECK(!SetupPanel::CheckEqDir(dir.u8string()).empty());
	std::ofstream(dir / "eqtext.txt") << "x";
	CHECK(SetupPanel::CheckEqDir(dir.u8string()).empty());
}

TEST(SettingsTablePlacesEveryKey)
{
	// Every Gnomebrew.ini key says where the OPTIONS screen shows it (or that it's hidden), and its
	// default is one its control can show.
	auto same_value = [](const std::string &a, const std::string &b) {
		if (a == b)
			return true;
		char *end_a = nullptr, *end_b = nullptr;
		double x = std::strtod(a.c_str(), &end_a), y = std::strtod(b.c_str(), &end_b);
		return !a.empty() && !b.empty() && *end_a == '\0' && *end_b == '\0' && std::fabs(x - y) < 1e-4;
	};
	auto all = settings::All();
	CHECK(all.size() > 100);
	for (size_t i = 0; i < all.size(); ++i) {
		const settings::Setting &setting = all[i];
		std::string name = std::string(setting.section) + " " + setting.key;
		bool placed = setting.ui.page != settings::Page::Unset;
		CHECK(placed);
		if (!placed)
			printf("  not placed: %s\n", name.c_str());
		CHECK(settings::Find(setting.section, setting.key) == &setting); // no key twice
		if (setting.ui.page == settings::Page::Hidden || !placed)
			continue;
		CHECK(*setting.ui.label != '\0');
		// What it does and its default, on its own (the Luclin pairs' second key and the Luclin
		// races after the first share the first's), and that it waits for a restart if it does.
		std::string help = settings::Help(setting);
		CHECK(help.find("Default: ") != std::string::npos);
		if (help.find("Default: ") == std::string::npos)
			printf("  no default in the comment: %s\n", name.c_str());
		CHECK(!setting.ui.restart || help.find("Read as Gnomebrew starts") != std::string::npos);
		CHECK(*setting.comment || std::string(setting.key).rfind("UseLuclin", 0) == 0);
		std::string value = setting.value;
		switch (setting.ui.kind) {
		case settings::Kind::Bool:
			CHECK(value == "0" || value == "1" || value == "TRUE" || value == "FALSE" || value == "true" ||
			      value == "false");
			CHECK(settings::BoolValue(setting, settings::BoolText(setting, true)));
			CHECK(!settings::BoolValue(setting, settings::BoolText(setting, false)));
			break;
		case settings::Kind::Int:
		case settings::Kind::Real: {
			double number = std::atof(setting.value);
			CHECK(setting.ui.low < setting.ui.high);
			CHECK(number >= setting.ui.low && number <= setting.ui.high);
			break;
		}
		case settings::Kind::Choice: {
			bool listed = false;
			for (const settings::Choice &choice : setting.ui.choices)
				listed |= same_value(value, choice.value);
			CHECK(listed);
			if (!listed)
				printf("  default not a choice: %s\n", name.c_str());
			break;
		}
		default:
			break;
		}
		// A second checkbox (Female) goes on the row of the one before it.
		if (setting.ui.column == 1) {
			CHECK(i > 0 && all[i - 1].ui.page == setting.ui.page && all[i - 1].ui.kind == settings::Kind::Bool &&
			      std::string(all[i - 1].ui.label) == setting.ui.label);
		}
	}
	// The spellings a checkbox keeps, and the comment the keys under one share.
	const settings::Setting *grass = settings::Find("Defaults", "ShowGrass");
	const settings::Setting *alarm = settings::Find("defaults", "showalarmwindow");
	const settings::Setting *vsync = settings::Find("Display", "VSync");
	CHECK(grass && settings::BoolText(*grass, false) == "FALSE");
	CHECK(alarm && settings::BoolText(*alarm, true) == "true");
	CHECK(vsync && settings::BoolText(*vsync, true) == "1");
	CHECK(grass && settings::BoolValue(*grass, "")); // empty: the default, on
	const settings::Setting *female = settings::Find("Defaults", "UseLuclinGnomeFemale");
	CHECK(female && settings::Help(*female).find("Luclin model") != std::string::npos);
	const settings::Setting *height = settings::Find("Display", "Height");
	CHECK(height && settings::Help(*height).find("game resolution") != std::string::npos);
}

#ifdef GNOMEBREW_SINGLE_PLAYER
TEST(SinglePlayerSha256)
{
	auto hash = [](const std::string &text) {
		sp::Sha256 sha;
		sha.Update(text.data(), text.size());
		return sha.HexDigest();
	};
	CHECK(hash("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	CHECK(hash("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	CHECK(hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
	      "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
	std::string million(1000000, 'a'); // across many 64-byte blocks, fed in odd pieces
	sp::Sha256 sha;
	for (size_t at = 0; at < million.size(); at += 777)
		sha.Update(million.data() + at, std::min<size_t>(777, million.size() - at));
	CHECK(sha.HexDigest() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(SinglePlayerZipReader)
{
	// A zip made here: a stored entry, a deflated one (raw deflate, no zlib header) and a folder.
	const uint8_t deflated[] = {0xf3, 0x48, 0xcd, 0xc9, 0xc9, 0xd7, 0x51, 0xf0, 0xcb, 0x2f, 0x2a, 0x4a, 0x2c, 0xc9, 0x50,
		0x54, 0xf0, 0xc0, 0xcf, 0x07, 0x00};
	const std::string norrath = "Hello, Norrath! Hello, Norrath! Hello, Norrath!";
	struct File
	{
		std::string name;
		uint16_t method;
		std::vector<uint8_t> data;
		std::string plain;
	};
	std::vector<File> files = {{"bundle.ini", 0, Text("[bundle]\nformat=1\n"), "[bundle]\nformat=1\n"},
		{"bin\\conf\\a.txt", 8, std::vector<uint8_t>(deflated, deflated + sizeof(deflated)), norrath}, {"empty/", 0, {}, ""}};
	std::vector<uint8_t> zip, central;
	auto u16 = [](std::vector<uint8_t> &v, uint32_t x) {
		v.push_back(static_cast<uint8_t>(x));
		v.push_back(static_cast<uint8_t>(x >> 8));
	};
	auto u32 = [&](std::vector<uint8_t> &v, uint32_t x) {
		u16(v, x & 0xffff);
		u16(v, x >> 16);
	};
	for (const auto &f : files) {
		uint32_t crc = sp::Crc32(reinterpret_cast<const uint8_t *>(f.plain.data()), f.plain.size());
		uint32_t offset = static_cast<uint32_t>(zip.size());
		u32(zip, 0x04034b50);
		u16(zip, 20);
		u16(zip, 0);
		u16(zip, f.method);
		u32(zip, 0);
		u32(zip, crc);
		u32(zip, static_cast<uint32_t>(f.data.size()));
		u32(zip, static_cast<uint32_t>(f.plain.size()));
		u16(zip, static_cast<uint32_t>(f.name.size()));
		u16(zip, 0);
		zip.insert(zip.end(), f.name.begin(), f.name.end());
		zip.insert(zip.end(), f.data.begin(), f.data.end());
		u32(central, 0x02014b50);
		u16(central, 20);
		u16(central, 20);
		u16(central, 0);
		u16(central, f.method);
		u32(central, 0);
		u32(central, crc);
		u32(central, static_cast<uint32_t>(f.data.size()));
		u32(central, static_cast<uint32_t>(f.plain.size()));
		u16(central, static_cast<uint32_t>(f.name.size()));
		u16(central, 0);
		u16(central, 0);
		u16(central, 0);
		u16(central, 0);
		u32(central, 0);
		u32(central, offset);
		central.insert(central.end(), f.name.begin(), f.name.end());
	}
	uint32_t cd_offset = static_cast<uint32_t>(zip.size());
	zip.insert(zip.end(), central.begin(), central.end());
	u32(zip, 0x06054b50);
	u16(zip, 0);
	u16(zip, 0);
	u16(zip, static_cast<uint32_t>(files.size()));
	u16(zip, static_cast<uint32_t>(files.size()));
	u32(zip, static_cast<uint32_t>(central.size()));
	u32(zip, cd_offset);
	u16(zip, 0);
	std::filesystem::path path = TempDir() / "bundle.zip";
	std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(zip.data()), static_cast<std::streamsize>(zip.size()));

	sp::ZipReader reader;
	std::string error;
	CHECK(reader.Open(path.u8string(), error));
	CHECK(reader.Entries().size() == 3);
	CHECK(reader.Entries().size() == 3 && reader.Entries()[1].name == "bin/conf/a.txt"); // '\' made '/'
	std::filesystem::path out = TempDir() / "unzipped";
	uint64_t last = 0;
	CHECK(reader.ExtractAll(out.u8string(), [&](uint64_t done, uint64_t) { last = done; return true; }, error));
	std::ifstream a(out / "bin" / "conf" / "a.txt", std::ios::binary);
	std::string text((std::istreambuf_iterator<char>(a)), std::istreambuf_iterator<char>());
	CHECK(text == norrath);
	CHECK(std::filesystem::is_directory(out / "empty"));
	CHECK(last == norrath.size() + files[0].plain.size());

	// Paths that would leave the folder aren't unpacked.
	CHECK(sp::ZipReader::SafePath("a/./b//c.txt") == "a/b/c.txt");
	CHECK(sp::ZipReader::SafePath("../evil.txt").empty());
	CHECK(sp::ZipReader::SafePath("a/../../evil.txt").empty());
	CHECK(sp::ZipReader::SafePath("/etc/passwd").empty());
	CHECK(sp::ZipReader::SafePath("C:/Windows/evil.dll").empty());
}

TEST(SinglePlayerPins)
{
	sp::Pins pins;
	std::string error;
	CHECK(sp::ParsePins(sp::BuiltInPins(), pins, error));
	CHECK(pins.repository == "jcon321/Gnomebrew-SinglePlayer-Server");
	CHECK(pins.ReleasesUrl() == "https://api.github.com/repos/jcon321/Gnomebrew-SinglePlayer-Server/releases?per_page=30");
	CHECK(pins.db_port != 0 && pins.login_port == 6000 && !pins.server_name.empty());
	CHECK(pins.zip_suffix == "-win64.zip" && pins.info_asset == "bundle-info.ini");
	sp::Pins other;
	CHECK(sp::ParsePins("[source]\nreleases_url=file:///tmp/releases.json\n", other, error));
	CHECK(other.ReleasesUrl() == "file:///tmp/releases.json");
	CHECK(!sp::ParsePins("[server]\ndb_port=many\n", other, error));
}

TEST(SinglePlayerJson)
{
	sp::Json json;
	std::string error;
	CHECK(sp::Json::Parse(R"([{"tag_name": "v1.0.0", "draft": false, "size": 312000000, "name": "caf\u00e9 \ud83d\ude00",
		"assets": [{"name": "a\"b", "x": null}], "n": -1.5e2}])", json, error));
	CHECK(json.type == sp::Json::Type::Array && json.array.size() == 1);
	const sp::Json &release = json.array[0];
	CHECK(release.Str("tag_name") == "v1.0.0" && !release.Bool("draft") && release.Num("size") == 312000000);
	CHECK(release.Str("name") == "caf\xc3\xa9 \xf0\x9f\x98\x80"); // UTF-8, the surrogate pair joined
	CHECK(release["assets"].array.size() == 1 && release["assets"].array[0].Str("name") == "a\"b");
	CHECK(release.Num("n") == -150);
	CHECK(release["missing"].type == sp::Json::Type::Null && release.Str("missing").empty());
	CHECK(!sp::Json::Parse("[1, 2", json, error));
	CHECK(!sp::Json::Parse("{\"a\": 1} x", json, error));
	CHECK(!sp::Json::Parse("", json, error));
}
#endif

TEST(LoginGuardDeniesTakp)
{
	// TAKP's live servers, by name (any case, a trailing dot, any subdomain) and by address.
	CHECK(!LoginGuard::DeniedByName("loginserver.takproject.net").empty());
	CHECK(!LoginGuard::DeniedByName(" LoginServer.TAKProject.NET. ").empty());
	CHECK(!LoginGuard::DeniedByName("takproject.net").empty());
	CHECK(!LoginGuard::DeniedByName("70.35.159.18").empty());
	CHECK(LoginGuard::DeniedByName("nottakproject.net").empty());
	CHECK(LoginGuard::DeniedByName("takproject.net.example.com").empty());
	CHECK(LoginGuard::DeniedByName("127.0.0.1").empty());
	CHECK(LoginGuard::DeniedByName("").empty());
	CHECK(LoginGuard::Check("127.0.0.1").empty());
	CHECK(LoginGuard::Check("localhost").empty());
	CHECK(!LoginGuard::Check("70.35.159.18").empty());
	CHECK(!LoginGuard::Check("loginserver.takproject.net").empty());
}

TEST(AnimationRates)
{
	// PlayAnimationTrack2's speeds: a Luclin model at the normal speed, then at another, then the
	// old models'.
	using render::AnimationRate;
	CHECK(AnimationRate(32, 1, true, 0, 1, 0) == 0.5f);    // P01, an idle
	CHECK(AnimationRate(26, 1, true, 0, 1, 0) == 0.5f);    // O01, sitting down
	CHECK(AnimationRate(73, 1, true, 0, 1, 0) == 0.5f);    // getting up
	CHECK(AnimationRate(17, 1, true, 0, 1, 1) == 0.5f);    // a woman's walk
	CHECK(AnimationRate(17, 1, true, 0, 1, 0) == 1);       // a man's
	CHECK(AnimationRate(27, 1, true, 0, 1, 0) == 0.75f);   // S01, a social
	CHECK(AnimationRate(18, 1, true, 0, 1, 0) == 1);       // L02, a run
	CHECK(AnimationRate(17, 2, true, 0, 1, 1) == 1.5f);    // a woman's walk at 2: three quarters
	CHECK(AnimationRate(17, 2, true, 0, 1, 0) == 2);
	CHECK(AnimationRate(18, 2, true, 0, 60, 0) == 0.5f);   // a skeleton's run, variant A
	CHECK(AnimationRate(18, 2, true, 1, 60, 0) == 2);      // in variant B
	CHECK(AnimationRate(32, 1, false, 0, 1, 0) == 1);      // an old model's idle
	CHECK(AnimationRate(18, 2, false, 0, 216, 0) == 0.8f); // the horse's run
	CHECK(AnimationRate(32, 1, false, 0, 216, 0) == 0.5f);
	CHECK(AnimationRate(32, 1, false, 0, 42, 2) == 0.5f);
	CHECK(AnimationRate(17, 1, false, 0, 42, 2) == 1);
	CHECK(render::AnimationNumber("L01") == 17 && render::AnimationNumber("S01") == 27 &&
		  render::AnimationNumber("XYZ") == -1);
}

TEST(StandingVariants)
{
	// PlayAnimationTrack2's P08 and O02, after anything but a movement animation.
	using render::StandingVariant;
	CHECK(StandingVariant(32, 32) == 32); // P01 stays
	CHECK(StandingVariant(32, 17) == 32); // after a walk
	CHECK(StandingVariant(32, 18) == 71); // a run
	CHECK(StandingVariant(32, 26) == 71); // a fidget
	CHECK(StandingVariant(32, 71) == 71);
	CHECK(StandingVariant(26, 32) == 26);
	CHECK(StandingVariant(26, 71) == 72);
	CHECK(StandingVariant(17, 71) == 17); // anything else as it is
}

TEST(TransformWithinAnother)
{
	// A ParentLocal cloud's bone in its parent's space, and back.
	render::Transform parent{render::AxisAngle({0, 0, 1}, 1.1f), {3, -2, 5}, 4}, bone{render::AxisAngle({1, 0, 0}, 0.7f), {7, 1, -6}, 2};
	render::Transform back = parent * parent.Within(bone);
	render::Vec3 p{1, 2, 3};
	CHECK(render::Length(back.Apply(p) - bone.Apply(p)) < 0.001f);
	CHECK(std::fabs(back.scale - bone.scale) < 0.001f);
}

TEST(SmallTexturesHaveNoMipmaps)
{
	auto levels = [](int width, int height) {
		Image image;
		image.width = width;
		image.height = height;
		image.pixels.assign(static_cast<size_t>(width) * height, 0xff804020);
		return render::MakeTexture(image)->levels.size();
	};
	CHECK(levels(16, 16) == 1);
	CHECK(levels(32, 32) == 1);
	CHECK(levels(64, 32) == 7);
	CHECK(levels(64, 64) == 7);
}

TEST(MeleeClassesHaveNoSpellGems)
{
	for (int c = 1; c <= 15; ++c)
		CHECK(IsSpellcaster(c) == (c != 1 && c != 7 && c != 9));
}

TEST(HeldCursorMovesOnlyWithTheMouse)
{
	HeldCursor held;
	bool still = true;
	for (int i = 0; i < 100; ++i)
		still = still && held.X(0, 1366, 1920) == 0 && held.Y(0, 768, 1080) == 0;
	CHECK(still); // put back where it was: no move
	int there = 0, back = 0;
	for (int i = 0; i < 1920; ++i)
		there += held.X(1, 1366, 1920); // a pixel at a time, none lost
	for (int i = 0; i < 1920; ++i)
		back += held.X(-1, 1366, 1920);
	CHECK(there == 1366 && back == -1366);
	CHECK(held.Y(7, 1080, 1080) == 7 && held.Y(-3, 1080, 1080) == -3);
}

TEST(MouseTurnIsToldAndEnds)
{
	// 3 a frame of 16 ms with the odd frame the mouse had nothing for: one steady way, never 0.
	MouseTurnSpeed turn;
	CHECK(turn.Speed() == 0);
	bool steady = true;
	for (int i = 0; i < 60; ++i) {
		turn.Step(i % 3 == 2 ? 0.0f : 3.0f, 16);
		steady = steady && turn.Speed() >= 1 && turn.Speed() <= 12;
	}
	CHECK(steady);
	turn.Step(-40, 16); // a flick back: at once, at the keys' most
	CHECK(turn.Speed() == -12);
	turn.Step(-0.1f, 16);
	for (int i = 0; i < 5; ++i)
		turn.Step(0, 16);
	CHECK(turn.Speed() < 0); // still for 80 ms
	turn.Step(0, 16);
	turn.Step(0, 16);
	CHECK(turn.Speed() == 0);

	// The end of a turn goes out as soon as the pace allows, once, not at the next second.
	ZoneSession zone;
	int sent = 0;
	zone.SetVerbose(true);
	zone.SetLogger([&](const std::string &line) { sent += line == "[zone] -> OP_ClientUpdate"; });
	zone.EnterZoneForTests(1);
	const uint64_t now = ZoneSession::Now() + 100;
	ZoneMovement m;
	zone.SetMovement(m);
	m.heading = 10;
	m.heading_speed = 5;
	zone.SetMovement(m);
	zone.SendMovementForTests(now);
	CHECK(sent == 1);
	m.heading_speed = 0;
	zone.SetMovement(m);
	zone.SendMovementForTests(now + 100);
	CHECK(sent == 1);
	zone.SetMovement(m);
	zone.SendMovementForTests(now + 200);
	CHECK(sent == 2);
	zone.SetMovement(m);
	zone.SendMovementForTests(now + 400);
	CHECK(sent == 2);
}

TEST(LegsWalkUnderACast)
{
	// CDisplay's constructor's tables: casting and swings leave the legs free, emotes are cut short.
	CHECK(render::IsUpperBodyAnimation(42) && render::IsUpperBodyAnimation(5) && render::IsUpperBodyAnimation(39));
	CHECK(!render::IsUpperBodyAnimation(1) && !render::IsUpperBodyAnimation(10) && !render::IsUpperBodyAnimation(45) &&
		  !render::IsUpperBodyAnimation(17));
	CHECK(!render::IsInterruptibleAnimation(42) && !render::IsInterruptibleAnimation(16) && !render::IsInterruptibleAnimation(33));
	CHECK(render::IsInterruptibleAnimation(27) && render::IsInterruptibleAnimation(48) && render::IsInterruptibleAnimation(34));

	WldSkeleton skeleton;
	auto add = [&](const char *name, int parent) {
		WldSkeleton::Bone bone;
		bone.name = name;
		bone.parent = parent;
		skeleton.bones.push_back(bone);
	};
	add("HUM_DAG", -1);
	add("HUMCHCHEST_DAG", 0); // a Luclin model's, its thighs' parent
	add("HUMTHTHIGHL_DAG", 1);
	add("HUMCHCHEST1_DAG", 1);
	add("HUMFIHANDL_DAG", 3);
	add("HUML_POINT_DAG", 4);
	add("HUMLEGR_POINT_DAG", 2);
	std::vector<bool> upper = render::UpperBodyBones(skeleton, "HUM");
	CHECK((upper == std::vector<bool>{false, false, false, true, true, true, false}));

	// Each half moves by its own animation, the legs' looping.
	auto moved = [&](float x) {
		render::SkeletonAnimation animation;
		WldBoneTransform pose{};
		pose.w = 1;
		pose.scale = 1;
		pose.shift.x = x;
		animation.frames.assign(skeleton.bones.size(), {pose, pose});
		animation.length = 2;
		return animation;
	};
	render::SkeletonAnimation cast = moved(10), walk = moved(1);
	std::vector<render::Transform> bones = render::PoseSkeleton(skeleton, &cast, 0, true, &walk, 550, &upper);
	CHECK(bones[2].translation.x == 3 && bones[3].translation.x == 12 && bones[5].translation.x == 32);
	bones = render::PoseSkeleton(skeleton, &cast, 0);
	CHECK(bones[2].translation.x == 30);

	// t3dDagFadeToNewTrack: a quarter of the walk still shows, the cast's legs included.
	render::SkeletonFade fade;
	fade.animation = &walk;
	fade.weight = 0.25f;
	bones = render::PoseSkeleton(skeleton, &cast, 0, true, nullptr, 0, &upper, &fade);
	CHECK(std::fabs(bones[0].translation.x - 7.75f) < 1e-4f);
	fade.weight = 0;
	bones = render::PoseSkeleton(skeleton, &cast, 0, true, nullptr, 0, &upper, &fade);
	CHECK(bones[0].translation.x == 10);

	// isKeyEventValid: a priority 1 action over a walk, the idle or an emote at once; over a swing, a
	// cast, a jump or itself only once that has played through. Priority 0 waits for anything but an
	// idle over a walk or a run (ours, as the real client does: no walk on the spot as we stop).
	using render::TakesOverTrack;
	CHECK(TakesOverTrack(17, false, 2, 1) && TakesOverTrack(32, false, 2, 1) && TakesOverTrack(50, false, 2, 1));
	CHECK(!TakesOverTrack(2, false, 3, 1) && !TakesOverTrack(42, false, 2, 1) && !TakesOverTrack(19, false, 18, 1));
	CHECK(!TakesOverTrack(2, false, 2, 1) && TakesOverTrack(2, true, 3, 1) && TakesOverTrack(19, true, 18, 0));
	CHECK(TakesOverTrack(17, false, 32, 0) && TakesOverTrack(18, false, 71, 0) && !TakesOverTrack(34, false, 32, 0));
	CHECK(!TakesOverTrack(19, false, 32, 0) && !TakesOverTrack(19, false, 26, 0) && TakesOverTrack(19, false, 26, 1));
	CHECK(!TakesOverTrack(17, false, 26, 0) && !TakesOverTrack(26, false, 32, 0));
	CHECK(TakesOverTrack(2, false, 16, 1) && TakesOverTrack(19, false, 33, 0) && TakesOverTrack(42, false, 44, 1));
	CHECK(TakesOverTrack(2, false, 74, 1) && !TakesOverTrack(2, false, 74, 0) && TakesOverTrack(2, false, 3, 2));
	CHECK(TakesOverTrack(254, false, 2, 1)); // a new actor's nothing
	// What waits for the next idle: a swing (the last one), dropped by a refused walk.
	using render::DeferAnimation;
	CHECK(DeferAnimation(3, 32) == 3 && DeferAnimation(5, 3) == 5 && DeferAnimation(46, 32) == 46);
	CHECK(DeferAnimation(17, 3) == 32 && DeferAnimation(33, 3) == 32 && DeferAnimation(42, 3) == 3);
}

TEST(RebuiltModelGetsItsOwnHeadPoint)
{
	const char *eq_dir = std::getenv("MYCLIENT_EQDIR");
	if (!eq_dir) {
		printf("  (MYCLIENT_EQDIR not set: skipped)\n");
		return;
	}
	// An illusion (#race) rebuilds our model, maybe where the last one was: caches of a model's bones go
	// by CharacterModel::Id, which no model built later has.
	std::string error;
	render::CharacterModels models;
	CHECK(models.Open(eq_dir, error));
	render::CharacterAppearance look;
	look.race = 1;
	auto model = models.Build(look, error);
	CHECK(model != nullptr);
	float factor = 0;
	const uint64_t human = model->Id();
	const int human_head = NameSpriteHeadPoint(*model, factor);
	model.reset();
	look.race = 8;
	model = models.Build(look, error);
	CHECK(model != nullptr);
	CHECK(model->Id() != human);
	const int dwarf_head = NameSpriteHeadPoint(*model, factor);
	CHECK(human_head >= 0 && dwarf_head >= 0 && human_head != dwarf_head);
}

TEST(SharVahlRoyalGuardsAnimateWithLuclinModelsOff)
{
	const char *eq_dir = std::getenv("MYCLIENT_EQDIR");
	if (!eq_dir) {
		printf("  (MYCLIENT_EQDIR not set: skipped)\n");
		return;
	}
	// VSG (race 239) is built on the Luclin Vah Shir's bones and takes KEM's tracks, which only
	// globalkem_chr has: opened for its animations alone, the Vah Shir themselves keep the old model.
	std::string error;
	render::CharacterModels models;
	CHECK(models.Open(eq_dir, error, true));
	CHECK(models.AddZone(eq_dir, "sharvahl"));
	render::CharacterAppearance look;
	look.race = 239;
	look.gender = 2;
	look.texture = 0;
	auto guard = models.Build(look, error);
	CHECK(guard != nullptr && guard->Code() == "VSG" && guard->Luclin());
	CHECK(guard && guard->HasAnimation("P01") && guard->HasAnimation("L01") && guard->HasAnimation("C01"));
	look.race = 130;
	look.gender = 0;
	look.texture = 0xff;
	auto vah_shir = models.Build(look, error);
	CHECK(vah_shir != nullptr && vah_shir->Code() == "KEM" && !vah_shir->Luclin());
}

TEST(PoEarthDirtMoundsCarryTheirDust)
{
	const char *eq_dir = std::getenv("MYCLIENT_EQDIR");
	if (!eq_dir) {
		printf("  (MYCLIENT_EQDIR not set: skipped)\n");
		return;
	}
	// poeartha's POEDMND500 (28 of them) wander by their bones' tracks, four dust clouds on those
	// bones: the clouds go with them, where the rest of the zone's stay put.
	std::string error;
	render::ZoneScene scene;
	CHECK(scene.Load(eq_dir, "poeartha", error));
	size_t moved = 0;
	for (size_t i = 0; i < scene.EmitterCount(); ++i) {
		render::Vec3 a, b;
		CHECK(scene.EmitterAt(i, 1000, a) && scene.EmitterAt(i, 9000, b));
		if (render::Length(a - b) > 1)
			++moved;
	}
	CHECK(moved == 28 * 4);
}

TEST(CorpseNamesAsIDiedMakesThem)
{
	// A player's: "%s's corpse%u", the name whole. An NPC's (MakeNPCCorpseName): any of its last
	// three characters that's a digit ends it there, then "'s_corpse%u".
	CHECK(CorpseName("Replaytest", true, 0) == "Replaytest's corpse0");
	CHECK(CorpseName("Replaytest", true, 1234) == "Replaytest's corpse1234");
	CHECK(CorpseName("a_rat01", false, 77) == "a_rat's_corpse77");
	CHECK(CorpseName("a_rat001", false, 77) == "a_rat's_corpse77");
	CHECK(CorpseName("a_rat1001", false, 77) == "a_rat1's_corpse77"); // only the last three
	CHECK(CorpseName("Guard_Hanlon", false, 5) == "Guard_Hanlon's_corpse5");
	CHECK(CorpseName("ab1x", false, 5) == "ab's_corpse5");
	CHECK(CorpseName("a1", false, 5) == "a1's_corpse5"); // two characters: left alone
	std::string longname(70, 'x');
	CHECK(CorpseName(longname, false, 12345) == std::string(63 - 14, 'x') + "'s_corpse12345");
}

TEST(PetCommandsTakeTheSpawnListsFirst)
{
	// pinstSpawnList runs newest first: findEntityByPartialName's tie and IssuePetCommand 15's first
	// pet go to the newest spawn (ZoneSpawn::created), not the lowest id.
	ZoneSession zone;
	std::vector<std::string> sent;
	zone.SetLogger([&](const std::string &line) {
		if (line.rfind("[zone] -> OP_PetCommands", 0) == 0)
			sent.push_back(line.substr(10));
	});
	auto add = [&](uint16_t id, const char *name, uint32_t created, float x, uint16_t owner) {
		ZoneSpawn spawn;
		spawn.id = id;
		spawn.name = name;
		spawn.npc = 1;
		spawn.created = created;
		spawn.x = x;
		spawn.pet_owner = owner;
		zone.EditSpawnsForTests()[id] = spawn;
	};
	zone.EnterZoneForTests(1);
	add(10, "a_rat001", 1, 5.0f, 0);
	add(20, "a_rat002", 3, -5.0f, 0);
	add(30, "a_rat003", 2, 50.0f, 0);
	add(40, "Gabober000", 1, 0.0f, 1);
	add(50, "Kabarn000", 2, 0.0f, 1);
	WindowManager windows;
	PetWindow pets;
	std::vector<std::string> chat;
	uint16_t target = 0;
	PetWindow::Host host;
	host.eqstr = [](uint32_t id, const std::string &fallback) { return id == 13103 ? std::string("target") : fallback; };
	host.chat = [&](const std::string &line) { chat.push_back(line); };
	host.set_target = [&](uint16_t id) { target = id; };
	host.position = [] { return ZoneMovement{}; };
	pets.Attach(windows, zone, host);
	pets.Command("attack rat");
	CHECK(sent.size() == 1 && sent.back() == "OP_PetCommands 7 20"); // as near as 10, and newer
	pets.Command("target");
	CHECK(target == 50);
	CHECK(sent.size() == 1);
	zone.EditSpawnsForTests().erase(50);
	zone.EditSpawnsForTests().erase(40);
	pets.Command("target");
	CHECK(target == 50 && chat.size() == 2);
}

TEST(BoatFrameRoundTrips)
{
	// SavePC's ZoneEnter on a boat (vehicle_premove: from its center, turned back by its heading)
	// comes back out where it was through PlaceOnVehicle's vehicle_postmove.
	render::Vec3 boat{100, -40, -44}, us{103, -38, -42};
	float boat_heading = 96, heading = 200;
	VehicleMove back;
	back.from = boat;
	back.from_heading = boat_heading;
	render::Vec3 local = back.Carry(us);
	float local_heading = back.CarryHeading(heading);
	CHECK(std::fabs(render::Length(local) - render::Length(us - boat)) < 1e-3f);
	CHECK(std::fabs(local_heading - (heading - boat_heading)) < 1e-3f);
	VehicleMove out;
	out.to = boat;
	out.to_heading = boat_heading;
	render::Vec3 again = out.Carry(local);
	CHECK(render::Length(again - us) < 1e-3f);
	CHECK(std::fabs(out.CarryHeading(local_heading) - heading) < 1e-3f);
	// Race 141's sink: past 60 0.3 a tick (0.35 moving), past 30 0.2, past 15 and down to 0.4 0.1.
	CHECK(std::fabs(BoatLevitation::Sink(70, false, 1) - 0.3f) < 1e-6f);
	CHECK(std::fabs(BoatLevitation::Sink(70, true, 1) - 0.35f) < 1e-6f);
	CHECK(std::fabs(BoatLevitation::Sink(40, false, 1) - 0.2f) < 1e-6f);
	CHECK(std::fabs(BoatLevitation::Sink(20, true, 1) - 0.1f) < 1e-6f);
	CHECK(std::fabs(BoatLevitation::Sink(5, true, 1) - 0.1f) < 1e-6f);
	CHECK(BoatLevitation::Sink(0.3f, true, 1) == 0);
}

TEST(ParticleSwitchesGoToTheirRestingState)
{
	// CDisplay_ProcessSwitches for type 53: shut but resting open (load2's) it opens by itself in a few
	// frames and its effect starts, once; +0x4a set it never does; one on its way shut is shut.
	ZoneDoor spawn;
	spawn.type = 53;
	spawn.param = 101;
	std::vector<ZoneDoor> spawns;
	auto add = [&](uint8_t id, uint8_t open, uint8_t inverted, uint8_t stays, int16_t incline) {
		spawn.id = id;
		spawn.open = open;
		spawn.inverted = inverted;
		spawn.stays = stays;
		spawn.incline = incline;
		spawns.push_back(spawn);
	};
	add(1, 0, 1, 0, 0);
	add(2, 0, 1, 1, 0); // stays shut
	add(3, 3, 1, 0, 0); // closing, resting open
	add(4, 0, 0, 0, 0); // resting shut
	add(5, 0, 0, 0, 1); // by the hour: 5 to 18
	ZoneDoors doors;
	render::ZoneScene scene;
	doors.Spawn(spawns, 1000);
	std::vector<int> started, stopped;
	auto run = [&](uint64_t from, int hour) {
		started.clear();
		stopped.clear();
		for (uint64_t ms = from; ms < from + 500; ms += 20) {
			doors.Update(scene, ms, hour);
			for (const ZoneDoors::Particles &p : doors.TakeParticles())
				(p.start ? started : stopped).push_back(p.tag & 0xff);
		}
		std::sort(started.begin(), started.end());
	};
	run(1000, 12);
	CHECK((started == std::vector<int>{1, 3, 5}));
	CHECK(stopped.empty());
	run(2000, 12);
	CHECK(started.empty() && stopped.empty());
	run(3000, 22);
	CHECK(started.empty() && (stopped == std::vector<int>{5}));
}

TEST(ItemsOverPlateAndOnTheGround)
{
	const char *eq_dir = std::getenv("MYCLIENT_EQDIR");
	if (!eq_dir) {
		printf("  (MYCLIENT_EQDIR not set: skipped)\n");
		return;
	}
	std::string error;
	render::LuclinModels luclin;
	for (auto &race : luclin.use)
		race[0] = race[1] = true;
	// HandleMaterialEx: a body material of 200 and up is plate, with IT<material> on a Luclin chest.
	auto triangles = [&](render::CharacterModels &models, int slot, uint32_t material) {
		render::CharacterAppearance look;
		look.race = 1;
		look.texture = 0xff;
		look.equip[slot] = material;
		auto model = models.Build(look, error);
		return model ? model->TriangleCount() : size_t{0};
	};
	render::CharacterModels old_models, new_models;
	CHECK(old_models.Open(eq_dir, error));
	CHECK(new_models.Open(eq_dir, error, false, true, luclin));
	auto item = new_models.BuildItem("IT63", error);
	CHECK(item != nullptr);
	CHECK(triangles(old_models, 1, 3) != 0);
	CHECK(triangles(old_models, 1, 10063) == triangles(old_models, 1, 3));
	// An IT of 200 and up that's there.
	unsigned it = 200;
	while (it < 300 && !new_models.HasItemModel(it))
		++it;
	CHECK(it < 300);
	auto hung = new_models.BuildItem("IT" + std::to_string(it), error);
	CHECK(hung != nullptr);
	size_t with_item = triangles(new_models, 1, it), without = triangles(new_models, 1, 65000);
	CHECK(without != 0 && hung && with_item == without + hung->TriangleCount());
	CHECK(triangles(new_models, 2, it) == triangles(new_models, 2, 65000)); // the chest's alone

	// CreateActor: an item, the zone's object, the models' files, else a bag.
	CHECK(old_models.AddZone(eq_dir, "qeynos"));
	auto bag = old_models.BuildGroundItem("IT63_ACTORDEF", error);
	auto chest = old_models.BuildGroundItem("CHEST1_ACTORDEF", error);
	auto missing = old_models.BuildGroundItem("NOSUCH_ACTORDEF", error);
	auto creature = old_models.BuildGroundItem("HUM_ACTORDEF", error);
	CHECK(bag && bag->Code() == "IT63");
	CHECK(chest && chest->Code() == "CHEST1" && chest->TriangleCount() != 0);
	CHECK(missing && missing->Code() == "IT63");
	auto held_only = old_models.BuildGroundItem("IT76_ACTORDEF", error); // a mesh with no actor
	CHECK(held_only && held_only->Code() == "IT63");
	CHECK(creature && creature->Code() == "HUM" && creature->TriangleCount() != 0);
}

TEST(GroundItemsAreAsSolidAsTheirModels)
{
	const char *eq_dir = std::getenv("MYCLIENT_EQDIR");
	if (!eq_dir) {
		printf("  (MYCLIENT_EQDIR not set: skipped)\n");
		return;
	}
	std::string error;
	render::CharacterModels models;
	CHECK(models.Open(eq_dir, error, true));
	CHECK(models.AddZone(eq_dir, "qeynos"));
	auto solid = [&](const std::string &name) {
		auto model = models.BuildGroundItem(name, error);
		return model && model->HasSolidTriangles();
	};
	// The actor definition's flag 0x80 and its mesh's 0x10000: the tradeskill containers' meshes have
	// none, whatever volume CreateActor gives them.
	for (const char *name : {"IT63", "IT66", "IT69", "IT70", "IT73", "IT74", "IT128", "IT403"})
		CHECK(!solid(name));
	CHECK(solid("CHEST1"));

	// A floor with each solid item dropped at our feet: in the way and a floor, but never a trap.
	const float W = 500;
	// Wound as WLD polygons are, front up: they're solid from their front only.
	std::vector<render::Vec3> ground{{-W, -W, 0}, {W, W, 0}, {W, -W, 0}, {-W, -W, 0}, {-W, W, 0}, {W, W, 0}};
	int count = 0, stuck = 0;
	for (int it = 1; it < 12000; ++it) {
		if (!models.HasItemModel(static_cast<unsigned>(it)))
			continue;
		auto model = models.BuildItem("IT" + std::to_string(it), error);
		if (!model || !model->HasSolidTriangles())
			continue;
		++count;
		render::ZoneScene scene;
		scene.SetActor(1, ground);
		render::Transform at;
		at.translation = {0, 0, 0.5f};
		std::vector<render::Vec3> triangles;
		model->SolidTriangles(at, 0, "P01", true, triangles);
		float top = 0, z = 0;
		for (const render::Vec3 &p : triangles)
			top = std::max(top, p.z);
		scene.SetGroundItem(7, triangles);
		CHECK(scene.SolidGroundItems() == 1);
		// Over the highest one that faces up (its winding's normal down): only that side is a floor.
		render::Vec3 middle{0, 0, 0};
		bool level = false;
		for (size_t t = 0; t + 2 < triangles.size(); t += 3) {
			render::Vec3 at_middle = (triangles[t] + triangles[t + 1] + triangles[t + 2]) * (1.0f / 3);
			if (render::Cross(triangles[t + 1] - triangles[t], triangles[t + 2] - triangles[t]).z < -1e-3f && at_middle.z > middle.z) {
				middle = at_middle;
				level = true;
			}
		}
		if (level)
			CHECK(scene.FloorBelow({middle.x, middle.y, top + 5}, 100, z) && z > 0);
		else
			printf("  IT%d: nothing of it faces up\n", it);
		// One way out at least is open, whichever way we face.
		int out = 0;
		for (int way = 0; way < 8; ++way) {
			PlayerMovement me;
			me.Place({0, 0, 0}, way * 64.0f, 6, 0.46f, 0.7f, 0.4f);
			MoveControls keys;
			keys.forward = true;
			for (int ms = 0; ms < 3000; ms += 33)
				me.Step(keys, 33, scene);
			out += std::hypot(me.Feet().x, me.Feet().y) > 10 ? 1 : 0;
		}
		if (out < 8) {
			printf("  IT%d: out %d of 8 ways (top %.1f)\n", it, out, top);
			stuck += out == 0;
		}
		scene.RemoveGroundItem(7);
		CHECK(scene.FloorBelow({middle.x, middle.y, top + 5}, 100, z) && z == 0);
	}
	printf("  %d solid item models\n", count);
	CHECK(count > 0 && stuck == 0);
}

TEST(FormChangesTakeTheCloudsOnTheirBones)
{
	const char *eq_dir = std::getenv("MYCLIENT_EQDIR");
	if (!eq_dir) {
		printf("  (MYCLIENT_EQDIR not set: skipped)\n");
		return;
	}
	// do_change_form: the old actor's skeleton takes the clouds bound to it; another spawn's, and one
	// set down at a spot, stay.
	std::string error;
	render::CharacterModels models;
	SpellEffects effects;
	CHECK(models.Open(eq_dir, error));
	CHECK(effects.Load(eq_dir, error));
	render::CharacterAppearance look;
	look.race = 1;
	auto model = models.Build(look, error);
	CHECK(model != nullptr);
	auto find = [&](uint16_t, SpellEffects::Actor &actor) {
		actor.model = model.get();
		return true;
	};
	SpellEffects::Request request;
	request.stage = 2;
	request.old_effect = 101; // one cloud, on a bone
	request.emitters_only = true;
	request.cloud_ms = 60000;
	request.tag = 1;
	for (uint16_t spawn : {7, 8}) {
		request.caster = spawn;
		effects.Start(request, find);
	}
	request.caster = 7;
	request.at_point = true;
	effects.Start(request, find);
	CHECK(effects.OldCount() == 3);
	effects.ChangeForm(9);
	CHECK(effects.OldCount() == 3);
	effects.ChangeForm(7);
	CHECK(effects.OldCount() == 2);
	effects.ChangeForm(7);
	CHECK(effects.OldCount() == 2);
	effects.ChangeForm(8);
	CHECK(effects.OldCount() == 1);
}

TEST(TeleportTableIsTheZonesOrTheFiles)
{
	// DAT_007f7c80: `<zone>_tp.txt`'s until OP_SendZonepoints sends 1 to 127 entries; the first of an
	// index, as a signed 16 bits, is the one.
	ZoneDoors doors;
	std::vector<ZonePoint> sent;
	CHECK(doors.Teleport(1, sent) == nullptr);
	WriteTemp("testzone_tp.txt", "header\n1^10^20^30^40^2\n5^1^2^3^4^9\n\n7^0^0^0^0^1\n");
	doors.LoadTeleportTable(TempDir().string(), "testzone");
	const ZonePoint *point = doors.Teleport(1, sent);
	CHECK(point && point->y == 10 && point->x == 20 && point->z == 30 && point->heading == 40 && point->zone == 2);
	CHECK(doors.Teleport(7, sent) == nullptr); // past the empty line
	auto add = [&](uint32_t index, uint16_t zone) {
		ZonePoint p;
		p.index = index;
		p.zone = zone;
		sent.push_back(p);
	};
	add(98, 19);
	add(98, 33);
	add(0xffff, 12);
	point = doors.Teleport(98, sent);
	CHECK(point && point->zone == 19);
	point = doors.Teleport(-1, sent);
	CHECK(point && point->zone == 12);
	CHECK(doors.Teleport(1, sent) == nullptr); // the file's are gone
	while (sent.size() < 128)
		add(200, 1);
	CHECK(doors.Teleport(98, sent) == nullptr && doors.Teleport(1, sent)); // 128: not taken
}

TEST(PvpRules)
{
	// EQPlayer::AllowedToAttack (@0050996a), by the server's ruleset.
	using pvp::AllowedToAttack;
	using pvp::Fighter;
	auto player = [](uint16_t id, int level) {
		Fighter f;
		f.id = id;
		f.race = 1;
		f.level = level;
		return f;
	};
	auto spell = [](int id, int good, int spa) {
		SpellInfo s;
		s.id = id;
		s.good_effect = static_cast<uint8_t>(good);
		for (uint8_t &effect : s.spas)
			effect = 254;
		s.first_spa = s.spas[0] = static_cast<uint8_t>(spa);
		return s;
	};
	const SpellInfo nuke = spell(93, 0, 0), heal = spell(200, 1, 0), invis = spell(42, 1, 12), dispel = spell(49, 1, 27),
					bind = spell(35, 2, 25), rezz = spell(388, 2, 81), hero = spell(1771, 1, 82);
	Fighter them = player(2, 20), us = player(1, 20);
	us.us = true;
	pvp::Rules none;
	auto swing = [&](const pvp::Rules &r) { return AllowedToAttack(us, them, nullptr, nullptr, r, nullptr); };
	auto lands = [&](const pvp::Rules &r, const SpellInfo &s) { return AllowedToAttack(them, us, nullptr, nullptr, r, &s); };

	// No ruleset: both PvP, within 4 levels, 6 and up.
	CHECK(!swing(none) && !lands(none, nuke) && lands(none, heal));
	us.pvp = 1;
	CHECK(!swing(none) && !lands(none, heal)); // helping only between the same flags
	them.pvp = 1;
	CHECK(swing(none) && lands(none, nuke) && lands(none, heal));
	them.level = 24;
	CHECK(swing(none));
	them.level = 25;
	CHECK(!swing(none));
	them.level = us.level = 5;
	CHECK(!swing(none));
	them.level = us.level = 20;

	// An NPC always; a player's pet as its owner (but the levels apart by its own).
	Fighter pet = player(3, 12);
	pet.type = 1;
	CHECK(AllowedToAttack(us, pet, nullptr, nullptr, none, nullptr));
	CHECK(!AllowedToAttack(us, pet, nullptr, &them, none, nullptr)); // 8 levels apart
	pet.level = 18;
	CHECK(AllowedToAttack(us, pet, nullptr, &them, none, nullptr));
	them.pvp = us.pvp = 0;
	CHECK(!AllowedToAttack(us, pet, nullptr, &them, none, nullptr));
	// Never these races, nor as race 114.
	us.race = 72;
	CHECK(!AllowedToAttack(us, pet, nullptr, nullptr, none, nullptr));
	us.race = 1;

	// A duel: the opponent, whatever the flags; helping no one else, and no one of other flags.
	pvp::Rules duel;
	duel.dueling = true;
	duel.opponent = them.id;
	CHECK(swing(duel) && lands(duel, nuke) && lands(duel, heal));
	them.pvp = 1;
	CHECK(swing(duel) && lands(duel, nuke) && !lands(duel, heal));
	them.pvp = 0;
	duel.opponent = 9;
	CHECK(!swing(duel) && !lands(duel, nuke) && !lands(duel, heal));

	// Two guilded players' swings are the zone's to judge; spells aren't.
	us.guild = 1;
	them.guild = 2;
	CHECK(swing(none) && !lands(none, nuke));
	us.guild = them.guild = -1;

	// An arena: anything but a bind, with both in it.
	us.arena = true;
	CHECK(!swing(none));
	them.arena = true;
	CHECK(swing(none) && lands(none, nuke) && !lands(none, bind));
	us.arena = them.arena = false;

	// The race teams: within 8 levels, 6 and up, no flags asked.
	pvp::Rules races;
	races.ruleset = pvp::RaceTeams;
	them.level = 28;
	CHECK(swing(races) && lands(races, nuke));
	them.level = 29;
	CHECK(!swing(races));
	them.level = 20;

	// The deity teams: another team's at any level, but under 6 not in a newbie zone.
	pvp::Rules deities;
	deities.ruleset = pvp::DeityTeams;
	us.deity = 215;   // Tunare
	them.deity = 206; // Innoruuk
	CHECK(swing(deities) && lands(deities, nuke) && !lands(deities, heal) && lands(deities, dispel));
	them.level = 60;
	CHECK(swing(deities));
	them.level = 5;
	CHECK(swing(deities));
	deities.newbie_zone = true;
	CHECK(!swing(deities));
	them.level = 20;
	CHECK(swing(deities));
	them.deity = 204; // Karana: ours
	CHECK(!swing(deities) && !lands(deities, nuke) && lands(deities, heal));
	them.deity = 206;
	us.gm = true; // a GM's on everyone's team for a swing, not for a spell
	CHECK(!swing(deities) && lands(deities, nuke));
	us.gm = false;
	CHECK(pvp::NotOnSameDeity(215, 206, false, false) && !pvp::NotOnSameDeity(215, 206, true, false) &&
	      pvp::NotOnSameDeity(215, 206, true, true) && !pvp::NotOnSameDeity(396, 206, false, false) &&
	      pvp::NotOnSameDeity(215, 396, false, false));

	// Group only: an invisibility, and goodEffect 2 but a resurrection.
	CHECK(!lands(none, invis) && !lands(none, bind) && lands(none, rezz));
	them.in_our_group = true;
	CHECK(lands(none, invis) && lands(none, bind));
	them.in_our_group = false;
	them.gm = true;
	CHECK(lands(none, invis) && lands(none, bind));
	them.gm = false;
	CHECK(pvp::OnlyFromGroup(invis, true) && pvp::OnlyFromGroup(dispel, false) && !pvp::OnlyFromGroup(dispel, true) &&
	      !pvp::OnlyFromGroup(heal, false) && pvp::OnlyFromGroup(spell(1576, 1, 100), false));

	// Water between us stops a player's spell (not Call of the Hero), not a swing.
	them.water = 5;
	CHECK(!lands(none, heal) && lands(none, hero));
	them.pvp = us.pvp = 1;
	CHECK(swing(none));
	them.water = 0;
	them.pvp = us.pvp = 0;
	// Our own on ourselves; us as an NPC to fight.
	CHECK(AllowedToAttack(us, us, nullptr, nullptr, none, &nuke));
	us.become_npc = true;
	CHECK(swing(none) && lands(none, nuke));
	us.npc_max_level = them.level; // our own /becomenpc's level max
	CHECK(swing(none));
	us.npc_max_level = them.level - 1;
	CHECK(!swing(none));
}

// SetAmbientLight's and SetTimedFog's fog with the camera in a liquid (FogInLiquid).
TEST(FogInsideLiquids)
{
	using render::Environment;
	DayLight noon;
	noon.ambient = {0.757f, 0.757f, 0.757f};
	LiquidFog fog;
	CHECK(!FogInLiquid(Environment::Dry, noon, Vision::None, 1, fog));
	// trunc(24 * .757) * .757, trunc(57 * .757) * .757, and no blue, which is 1 at the least.
	CHECK(FogInLiquid(Environment::Water, noon, Vision::None, 1, fog));
	CHECK(fog.start == 0 && fog.end == 100 && fog.color == 0x0d2001);
	CHECK(FogInLiquid(Environment::Slime, noon, Vision::None, 1, fog) && fog.end == 50 && fog.color == 0x202001);
	CHECK(FogInLiquid(Environment::Lava, noon, Vision::None, 1, fog) && fog.end == 50 && fog.color == 0x920101);
	CHECK(FogInLiquid(Environment::VWater, noon, Vision::None, 1, fog) && fog.end == 50 && fog.color == 0x010147);
	CHECK(FogInLiquid(Environment::Water2, noon, Vision::None, 1, fog) && fog.start == 90 && fog.end == 100 && fog.color == 0x720101);
	CHECK(FogInLiquid(Environment::Water3, noon, Vision::None, 1, fog) && fog.start == 0 && fog.end == 400 && fog.color == 0x666e81);
	// Under a roof (no exposure) it's as dark as it goes, but for what infravision or ultravision sees.
	CHECK(FogInLiquid(Environment::Lava, noon, Vision::None, 0, fog) && fog.color == 0x010101);
	DayLight seen = noon;
	ApplyVision(seen, Vision::Ultravision, 0, false);
	CHECK(FogInLiquid(Environment::VWater, seen, Vision::Ultravision, 0, fog) && fog.color == 0x01011f);
	CHECK(FogInLiquid(Environment::Water, noon, Vision::Infravision, 1, fog) && fog.color == 0x0d2015);
	CHECK(FogInLiquid(Environment::Water2, noon, Vision::Infravision, 1, fog) && fog.color == 0x1c1d22);
}

// The server select banner's text, a pixel at a time (updateUIBannerAnimation).
TEST(BannerTickerRunsAndRepeats)
{
	struct Fixed : TextRenderer // 10 pixels a character
	{
		TextSize Measure(const std::string &text, int, int) override { return {static_cast<int>(text.size()) * 10, 20}; }
		void Draw(Canvas &, int, int, const std::string &, int, uint32_t, int) override {}
		void DrawWrapped(Canvas &, const Rect &, const std::string &, int, uint32_t, int) override {}
	} text;
	BannerTicker banner;
	banner.Show("", text);
	CHECK(!banner.Shown());
	banner.Show(std::string(200, 'x'), text);
	CHECK(banner.Rest().size() == BannerTicker::MaxChars);

	banner.Show("ab", text);
	CHECK(banner.Shown() && banner.X() == 0x198);
	for (int i = 0; i < 0x198 - 0x16; ++i)
		banner.Step(text);
	CHECK(banner.X() == 0x16 && banner.Rest() == "ab");
	for (int i = 0; i < 9; ++i) // its 10 pixels are off at 0x17 - 10
		banner.Step(text);
	CHECK(banner.X() == 0x16 && banner.Rest() == "b");
	for (int i = 0; i < 9; ++i)
		banner.Step(text);
	CHECK(banner.X() == 0x198 && banner.Rest() == "ab");

	banner.Advance(1000, false, text);
	banner.Advance(1055, false, text);
	CHECK(banner.X() == 0x198 - 5);
	banner.Advance(5000, true, text); // a dialog up
	banner.Advance(5010, false, text);
	CHECK(banner.X() == 0x198 - 6);
}

// The bots' trail (bots/trail.h): walking where someone walked.
TEST(BotTrailFollowsTheWayTheyWent)
{
	Trail trail;
	for (int i = 0; i <= 10; ++i) // north 50, then east 50
		trail.Add({0, i * 5.0f, 0});
	for (int i = 1; i <= 10; ++i)
		trail.Add({i * 5.0f, 50, 0});
	size_t size = trail.Size();
	trail.Add({51, 50, 0}); // too short a step to keep
	CHECK(trail.Size() == size);
	// Round the corner, not across it.
	Place at = {0, 0, 0}, goal = {50, 50, 0};
	float off = 0;
	int steps = 0;
	while (FlatDistance(at, goal) > 1 && ++steps < 200) {
		at = StepTowards(at, trail.Next(at, goal), 3);
		off = std::max(off, std::min(std::fabs(at.x), std::fabs(at.y - 50)));
	}
	CHECK(steps < 60 && off < 1);
	trail.Add({5000, 50, 0}); // a teleport: the old way doesn't lead there
	CHECK(trail.Size() == 1);
	trail.Clear();
	Place next = trail.Next({0, 0, 0}, goal);
	CHECK(next.x == 50 && next.y == 50);
	CHECK(std::fabs(HeadingTo({0, 0, 0}, {10, 0, 0}) - 128) < 0.01f && HeadingTo({0, 0, 0}, {0, 10, 0}) == 0);
}

// Bots keep up with their leader, stop when they do, and go where they went (bots/walk.h).
TEST(BotsFollow)
{
	CHECK(std::fabs(TickDistance(0.7f) * 20 - 29.87f) < 0.01f && std::fabs(WholeTenths(0.7f) - 0.7f) < 0.001f);
	struct One
	{
		Walker walk;
		Trail trail;
		bool going = false;
		int starts = 0;
	};
	std::vector<One> bots(5);
	LeaderMotion leader;
	Place them;
	uint64_t now = 1000;
	auto step = [&](const Place &to, float speed) {
		them = StepTowards(them, to, TickDistance(speed));
		now += 50;
		leader.Add(them, now);
		for (One &b : bots) {
			b.trail.Add(them);
			FollowStep s = PlanFollow(b.walk.at, leader, b.trail, 0.7f, b.going ? b.walk.speed : 0);
			b.starts += s.go && !b.going;
			b.going = s.go;
			if (s.go)
				b.walk.Step(s.towards, s.speed, 50);
			else
				b.walk.Coast(50);
		}
	};
	auto run = [&](const Place &to, float speed) {
		while (FlatDistance(them, to) > 0.1f)
			step(to, speed);
	};
	auto stand = [&] {
		for (int i = 0; i < 100; ++i)
			step(them, 0);
	};
	auto furthest = [&] {
		float most = 0;
		for (const One &b : bots)
			most = std::max(most, FlatDistance(b.walk.at, them));
		return most;
	};
	// Across a field, running: they start once, and stay with them.
	leader.Add(them, now);
	run({0, 600, 0}, 0.7f);
	CHECK(furthest() < 40);
	for (const One &b : bots)
		CHECK(b.starts == 1);
	stand();
	CHECK(furthest() < 20);
	for (const One &b : bots)
		CHECK(!b.going && b.walk.Still() && b.starts <= 2);
	// Walking.
	run({200, 600, 0}, 0.46f);
	CHECK(furthest() < 30);
	stand();
	// Round two corners: never off the way they went.
	std::vector<Place> corners = {{200, 600, 0}, {400, 600, 0}, {400, 800, 0}, {600, 800, 0}};
	for (One &b : bots) {
		b.walk.at = {180, 600, 0};
		b.trail.Clear();
	}
	float off = 0;
	for (size_t c = 1; c < corners.size(); ++c)
		while (FlatDistance(them, corners[c]) > 0.1f) {
			step(corners[c], 0.7f);
			for (const One &b : bots)
				off = std::max(off, std::min({std::fabs(b.walk.at.y - 600), std::fabs(b.walk.at.x - 400), std::fabs(b.walk.at.y - 800)}));
		}
	stand();
	CHECK(off < 1.5f && furthest() < 14);
	// Short turns this way and that, from wherever they stand: all of them come to rest.
	uint32_t seed = 1;
	auto any = [&](float from, float to) {
		seed = seed * 1664525 + 1013904223;
		return from + (to - from) * static_cast<float>(seed >> 16) / 65535;
	};
	for (int i = 0; i < 100; ++i) {
		for (One &b : bots)
			b.walk.at = {them.x + any(-30, 30), them.y + any(-30, 30), 0};
		for (int leg = 0; leg < 4; ++leg)
			run({them.x + any(-60, 60), them.y + any(-60, 60), 0}, 0.7f);
		for (int wait = 0; wait < 4; ++wait)
			stand();
		CHECK(furthest() < 14);
		for (const One &b : bots)
			CHECK(!b.going && b.walk.Still());
	}
}

// Whom a healer heals and with what (bots/healing.h).
TEST(BotHealerChooses)
{
	const std::vector<HealSpell> heals = {
		{1, 0, 100, 2000, 50, 100},    // small and quick
		{2, 1, 300, 4500, 200, 100},   // bigger
		{3, 2, 7500, 10000, 400, 100}, // Complete Healing
	};
	auto patient = [](int hp, int max_hp, float rate, bool priority = false) {
		Patient p;
		p.hp = hp;
		p.max_hp = max_hp;
		p.damage_per_s = rate;
		p.priority = priority;
		return p;
	};
	CHECK(!ChooseHeal({patient(900, 1000, 0)}, heals, 1000)); // well enough
	CHECK(!ChooseHeal({patient(0, 1000, 0)}, heals, 1000));   // dead
	CHECK(!ChooseHeal({patient(100, 1000, 0)}, heals, 10));   // no mana
	CHECK(!ChooseHeal({patient(100, 1000, 0)}, {}, 1000));
	// The cheapest that fills them.
	HealChoice c = ChooseHeal({patient(120, 200, 0)}, heals, 1000);
	CHECK(c && c.spell == 0);
	c = ChooseHeal({patient(500, 1000, 0)}, heals, 1000);
	CHECK(c && c.spell == 2);
	// Dying: one that lands before they do.
	c = ChooseHeal({patient(400, 1000, 60)}, heals, 1000);
	CHECK(c && c.spell != 2);
	c = ChooseHeal({patient(200, 1000, 60)}, heals, 1000);
	CHECK(c && c.spell == 0);
	// The one worse off; the leader sooner at the same health.
	c = ChooseHeal({patient(500, 1000, 0), patient(300, 1000, 0)}, heals, 1000);
	CHECK(c && c.patient == 1);
	c = ChooseHeal({patient(500, 1000, 0), patient(500, 1000, 0, true)}, heals, 1000);
	CHECK(c && c.patient == 1);
	// Damage that's coming counts.
	c = ChooseHeal({patient(700, 1000, 0), patient(720, 1000, 100)}, heals, 1000);
	CHECK(c && c.patient == 1);

	CHECK(HealWasted(patient(1000, 1000, 0), heals[1]));
	CHECK(!HealWasted(patient(1000, 1000, 20), heals[1])); // still being hit
	CHECK(!HealWasted(patient(700, 1000, 0), heals[1]));
}

// Bots log in nowhere but this computer.
TEST(BotsStayLocal)
{
	BotAccount account;
	account.host = "192.168.1.20";
	BotConnection away(account, nullptr, [](const std::string &) {});
	CHECK(!away.Start(0) && !away.Problem().empty() && away.Finished());
	account.host = "localhost";
	BotConnection here(account, nullptr, [](const std::string &) {});
	CHECK(here.Start(0) && !here.Finished());
	NewCharacter cleric = MakeCharacter("Test", 2);
	CHECK(cleric.class_id == 2 && cleric.wis > 75 && cleric.deity != 0);
}

// The bots there are, as Gnomebrew.ini keeps them.
TEST(BotRoster)
{
	auto roster = ReadRoster("Fernleaf:6:11:4,, Druid:2:1:1,broken,Bad:x:1:1");
	CHECK(roster.size() == 2 && roster[0].name == "Fernleaf" && roster[0].class_id == 6 && roster[0].race == 11 &&
		roster[0].level == 4 && roster[1].name == "Druid");
	CHECK(WriteRoster(roster) == "Fernleaf:6:11:4,Druid:2:1:1");
	BotRunner runner(nullptr, [](const std::string &) {});
	BotHooks hooks = runner.Hooks();
	hooks.set_roster(WriteRoster(roster));
	BotHooks::You you;
	you.name = "Druid";
	you.in_game = true;
	hooks.frame(you);
	auto lines = hooks.list();
	CHECK(lines.size() == 2 && lines[0] == "Fernleaf, level 4 Halfling Druid: offline");
	CHECK(lines.size() == 2 && lines[1] == "Druid, level 1 Human Cleric: online, played by you");
	std::string kept;
	CHECK(!hooks.roster_changed(kept));
	CHECK(hooks.can_switch("fernleaf").find("offline") != std::string::npos);
	CHECK(hooks.dismiss("Nobody").find("no bot") != std::string::npos);
	CHECK(hooks.remove("Nobody", {}).find("no bot") != std::string::npos && hooks.remove("druid", {}).find("You're playing") == 0);
	CHECK(hooks.deleted().empty());
	CHECK(hooks.sync("fernleaf").find("between zones") != std::string::npos);
	you.level = 10;
	hooks.frame(you);
	CHECK(hooks.sync("fernleaf").find("offline") != std::string::npos && hooks.sync("").find("None") != std::string::npos);
	CHECK(hooks.come("fernleaf").find("offline") != std::string::npos);

	// With the account each is on (SINGLE PLAYER's): none for one /bot add made, on "bot" and its name.
	auto accounts = ReadRoster("Fernleaf:6:11:4:singleplayer2,Grim:1:9:3");
	CHECK(accounts.size() == 2 && accounts[0].account == "singleplayer2" && accounts[0].level == 4 && accounts[1].account.empty());
	CHECK(WriteRoster(accounts) == "Fernleaf:6:11:4:singleplayer2,Grim:1:9:3");
	// The server's characters are the list from then on, in name order.
	hooks.set_characters({{"Zed", "singleplayer", 1, 1, 7}, {"Druid", "singleplayer2", 2, 1, 10}, {"Grim", "botgrim", 1, 9, 3}});
	CHECK(hooks.roster_changed(kept) && kept == "Druid:2:1:10:singleplayer2,Grim:1:9:3,Zed:1:1:7:singleplayer");
	hooks.set_characters({{"Zed", "singleplayer", 1, 1, 7}, {"Druid", "singleplayer2", 2, 1, 10}, {"Grim", "botgrim", 1, 9, 3}});
	CHECK(!hooks.roster_changed(kept));
	lines = hooks.list();
	CHECK(lines.size() == 3 && lines[0] == "Druid, level 10 Human Cleric: online, played by you" && lines[2] == "Zed, level 7 Human Warrior: offline");
}

// /bot add's class and race, and a character for each that can be.
TEST(NewBotsClassAndRace)
{
	CreationRules rules;
	std::mt19937 random(7);
	NewBot bot;
	auto parse = [&](const char *words) { return ParseNewBot(words, rules, random, bot); };
	CHECK(parse("").empty() && bot.class_id == 0);
	CHECK(parse("Druid halfling").empty() && bot.class_id == 6 && bot.race == 11);
	CHECK(parse("shadow knight dark elf").empty() && bot.class_id == 5 && bot.race == 6);
	CHECK(parse("shadowknight TROLL").empty() && bot.class_id == 5 && bot.race == 9);
	CHECK(parse("war dwa").empty() && bot.class_id == 1 && bot.race == 8);
	CHECK(!parse("dwarf warrior").empty());
	CHECK(!parse("m").empty());             // monk or magician
	CHECK(!parse("warrior half").empty());  // half elf or halfling
	CHECK(!parse("druid troll").empty());
	CHECK(!parse("druid hobbit").empty());
	std::set<int> faces; // 0..7 at random, as character creation rolls them
	for (int i = 0; i < 200 && parse("cleric").empty(); ++i)
		faces.insert(bot.face);
	CHECK(faces.size() == 8 && *faces.begin() == 0 && *faces.rbegin() == 7);
	CHECK(MakeCharacter("Test", 2, 1, 0, 5).face == 5);
	std::set<uint16_t> seen;
	for (int i = 0; i < 200; ++i) {
		CHECK(parse("druid").empty() && rules.CanBeClass(bot.race, 6));
		seen.insert(bot.race);
	}
	CHECK(seen.size() == 4); // human, wood elf, half elf, halfling
	rules.AllowPaineel();
	int made = 0;
	for (uint16_t race : CreationRules::RaceButtons)
		for (uint8_t class_id : CreationRules::ClassButtons)
			if (rules.CanBeClass(race, class_id)) {
				NewCharacter c = MakeCharacter("Test", class_id, race, 1);
				int deity = 0, cities = 0;
				while (deity < CreationRules::DeityCount && CreationRules::Deities[deity] != c.deity)
					++deity;
				for (int city = 0; city < CreationRules::CityCount; ++city)
					cities += rules.CityCanStart(city, race, deity, class_id);
				CHECK(c.race == race && c.gender == 1 && rules.CanWorship(race, class_id, deity) && cities > 0);
				CHECK(c.start.zone != 0);
				++made;
			}
	CHECK(made > 50);
}

// A switch's session half: the characters trade places, whoever runs each session keeps its hooks.
TEST(SwapCharacterTradesSessions)
{
	ZoneSession mine, theirs;
	int my_lines = 0, my_buffs = 0, their_buffs = 0;
	mine.SetLogger([&](const std::string &) { ++my_lines; });
	mine.current_buffs = [&](ZoneBuff *) { ++my_buffs; };
	theirs.current_buffs = [&](ZoneBuff *) { ++their_buffs; };
	mine.EditProfile().name = "Warrior";
	mine.EditProfile().zone_id = 1;
	mine.EditItems()[5].name = "Sword";
	theirs.EditProfile().name = "Cleric";
	theirs.EditProfile().zone_id = 2;
	const ZoneProfile *profile = &mine.Profile(); // the modules' addresses hold
	const auto *items = &mine.Items();
	mine.SwapCharacter(theirs);
	CHECK(&mine.Profile() == profile && &mine.Items() == items);
	CHECK(mine.Profile().name == "Cleric" && mine.Profile().zone_id == 2 && mine.Items().empty());
	CHECK(theirs.Profile().name == "Warrior" && theirs.Items().count(5) == 1);
	mine.current_buffs(nullptr);
	CHECK(my_buffs == 1 && their_buffs == 0);
	theirs.current_buffs(nullptr);
	CHECK(their_buffs == 1);
	mine.SwapCharacter(theirs);
	CHECK(mine.Profile().name == "Warrior" && mine.Items().count(5) == 1 && theirs.Profile().name == "Cleric");
	mine.SwapCharacter(mine);
	CHECK(mine.Profile().name == "Warrior");
}

// And the rest of it: what's saved goes back as it was, times and all.
TEST(CharacterStateComesBack)
{
	Buffs buffs;
	ZoneBuff buff;
	buff.type = 2;
	buff.spell = 202;
	buff.duration = 27;
	buffs.Put(3, buff);
	Buffs::State saved = buffs.Save();
	Buffs other;
	other.Restore(saved);
	CHECK(other.Slot(3).spell == 202 && other.Slot(3).duration == 27 && other.Slot(0).type == 0);
	CHECK(other.Save().tick_ms == saved.tick_ms);

	SpellCast cast;
	SpellCast::State state;
	state.spell = 200;
	state.gem = 2;
	state.timeout = 12500;
	state.cast_ms = 2500;
	state.recast_ms[2] = 20000;
	state.fizzle_ms = 20000;
	state.ability_ms = 99000;
	state.waiting = state.casts = 1;
	cast.Restore(state);
	CHECK(cast.Casting() && cast.Waiting() && !cast.AbilityReady(98999) && cast.AbilityReady(99000));
	SpellCast::State back = cast.Save();
	CHECK(back.spell == 200 && back.gem == 2 && back.timeout == 12500 && back.cast_ms == 2500 && back.recast_ms[2] == 20000 &&
		back.fizzle_ms == 20000 && back.waiting == 1 && back.casts == 1);
}

// The label on a buff's icon (ours): the largest unit whole, as Zeal's.
TEST(BuffTimeText)
{
	CHECK(Buffs::TimeText(-1).empty());
	CHECK(Buffs::TimeText(1) == "1s" && Buffs::TimeText(59) == "59s");
	CHECK(Buffs::TimeText(60) == "1m" && Buffs::TimeText(3599) == "59m");
	CHECK(Buffs::TimeText(3600) == "1h" && Buffs::TimeText(60000) == "16h");
}

// The item display's enhanced text (ours, EnhancedItemInfo: frontend/item_info.h), and eqgame's without it.
TEST(EnhancedItemText)
{
	CHECK(ItemInfo::Coins(1234) == "1p 2g 3s 4c" && ItemInfo::Coins(500) == "0p 5g 0s 0c" && ItemInfo::Coins(-1) == "0p 0g 0s 0c");
	CHECK(ItemInfo::Ratio(10, 29) == "0.345" && ItemInfo::Ratio(0, 29).empty() && ItemInfo::Ratio(10, 0).empty());
	CHECK(ItemInfo::Highlight("Class: WAR ", true) == "<c \"#00FF00\">Class</c>: WAR ");

	ZoneSession zone;
	zone.EditProfile().class_id = 1;
	zone.EditProfile().race = 1;
	zone.EditProfile().level = 20;
	GameValues values;
	CHECK(!values.enhanced_item_info); // SINGLE PLAYER only: off until the front end says so
	values.enhanced_item_info = true;
	values.zone = &zone;
	ZoneItem sword;
	sword.name = "Sword";
	sword.item_type = 0;
	sword.damage = 10;
	sword.delay = 29;
	sword.no_drop = sword.no_rent = 1;
	sword.price = 1234;
	sword.classes = 1 << 1; // a cleric's
	sword.races = 0x3fff;
	auto has = [&](const char *text) { return ItemDisplayText(values, sword).find(text) != std::string::npos; };
	CHECK(has("DMG: 10  Ratio: 0.345") && has("Value: 1p 2g 3s 4c<BR>"));
	CHECK(has("<c \"#FF4040\">Class</c>: CLR") && has("<c \"#00FF00\">Race</c>:   ALL"));
	sword.no_drop = 0;
	CHECK(!has("Value:"));
	sword.no_drop = 1;
	values.enhanced_item_info = false;
	CHECK(has("DMG: 10  <BR>") && has("<BR>Class: CLR") && !has("Ratio") && !has("Value:") && !has("#00FF00"));
}

// The quest journal (ours, frontend/quest_journal.h): every page there's a link to is there, and what the pages say
// of a few quests is what their scripts do.
TEST(QuestJournalPages)
{
	QuestPages::Player me;
	me.name = "Tester";
	me.zone = "highkeep";
	me.class_id = 2;
	me.level = 50;
	me.carried = {{13112, 1}, {13790, 3}};
	me.banked = {{13790, 2}};
	auto page = [&](const std::string &address, bool hide = false) { return QuestPages::Page(address, me, hide); };
	auto links = [](const std::string &stml) {
		std::vector<std::string> out;
		const std::string mark = "WNDNOTIFY=\"";
		for (size_t at = stml.find(mark); at != std::string::npos; at = stml.find(mark, at)) {
			at += mark.size();
			out.push_back(QuestPages::Address(stml.substr(at, stml.find('"', at) - at)));
		}
		return out;
	};
	auto npc = [&](const std::string &name) { // its page, through the search
		for (const std::string &link : links(page("find " + name)))
			if (link.rfind("npc ", 0) == 0)
				return page(link);
		return std::string();
	};
	auto has = [](const std::string &text, const char *part) { return text.find(part) != std::string::npos; };

	std::set<std::string> seen = {"home"};
	std::vector<std::string> queue = {"home"}, missing;
	for (size_t i = 0; i < queue.size(); ++i) {
		const std::string text = page(queue[i]);
		if (queue[i].rfind("look ", 0) == 0) // the zone's to answer
			continue;
		if (text.empty() || text.find('{') != std::string::npos)
			missing.push_back(queue[i]);
		for (const std::string &link : links(text))
			if (seen.insert(link).second)
				queue.push_back(link);
	}
	CHECK(missing.empty() && queue.size() > 10000);
	if (!missing.empty())
		printf("  %zu pages missing, the first '%s'\n", missing.size(), missing[0].c_str());

	CHECK(QuestPages::ItemLabel(13112) == QuestPages::Label::QuestItem && QuestPages::ItemLabel(1) == QuestPages::Label::None);
	CHECK(QuestPages::ItemLink(13112) == "<a WNDNOTIFY=\"0,quest item 13112\">QUEST ITEM</a>" && QuestPages::ItemLink(1).empty());
	const std::string tearon = npc("Tearon Bleanix");
	CHECK(has(tearon, "Say <c \"#FFFF80\">\"become a hero\"</c>") && has(tearon, "(Kindly or better)") && has(tearon, "50 experience"));
	CHECK(has(tearon, "quest item 13112") && has(tearon, "(you have 1)") && has(tearon, "Clerics of Tunare +25"));
	const std::string hidden = page(links(page("find Tearon Bleanix"))[0], true);
	CHECK(!has(hidden, "become a hero") && !has(hidden, "quest item 13108") && has(hidden, "quest reveal") && has(hidden, "quest item 13112"));
	CHECK(has(page("item 13790"), "you have 3, 2 in the bank") && has(page("carried"), "Captain Bosec"));
	CHECK(page("item 1").empty() && page("npc 99999").empty() && page("zone nowhere").empty() && page("").empty());
	CHECK(QuestPages::Address("0,something else").empty());
	// A cleric's epic, from its last step back: the orbs, and what's handed in for each.
	const std::string epic = page("steps 5532");
	CHECK(has(epic, "Omat Vastsea") && has(epic, "quest item 28019\"") && has(epic, "quest item 28050\""));

	// What a step's reward is handed in for: on the way, and only the last is a quest's.
	CHECK(has(page("item 28019"), "Leads to") && has(page("item 28019"), "quest steps 5532\""));
	CHECK(has(page("rewards W"), "quest steps 5532\"") && !has(page("rewards O"), "Orb of the Triumvirate"));

	// An ingredient only a gnome's talk tells of, for what's made with the kit and the patterns they give.
	CHECK(QuestPages::ItemLabel(10981) == QuestPages::Label::QuestItem && has(page("item 10981"), "An ingredient, says"));
	const std::string cap = page("steps 9091");
	CHECK(has(cap, "quest item 10981\"") && has(cap, "Tinkered Sewing Kit") && has(cap, "An Enchanted Cap Pattern") && has(cap, "quest look 9091\""));

	SidlDefinitions none; // without a skin there's no window, and nothing goes wrong
	QuestJournal::AddDefinitions(none);
	CHECK(!none.Piece(QuestJournal::Screen));
}

// What spells do in words (ours, frontend/spell_texts.h, generated from the server's data).
TEST(SpellTextsSayWhatSpellsDo)
{
	// Effect `effect` (from 1) of a spell, without its indent and number.
	auto effect = [](int id, int effect) {
		const SpellTexts::Spell *spell = SpellTexts::Find(id);
		std::string all = spell ? spell->effects : "", start = "&nbsp;&nbsp;" + std::to_string(effect) + ": ";
		size_t at = all.find(start);
		return at == std::string::npos ? "" : all.substr(at + start.size(), all.find("<BR>", at) - at - start.size());
	};
	auto says = [&](int id, int number, const std::string &text) {
		std::string is = effect(id, number);
		if (is != text)
			printf("  %d effect %d: '%s', not '%s'\n", id, number, is.c_str(), text.c_str());
		return is == text;
	};
	CHECK(says(14, 1, "Decrease Hitpoints by 6 (L1) to 8 (L4)"));     // Strike
	CHECK(says(40, 1, "Increase Strength by 5 (L1) to 10 (L6)"));     // Strengthen
	CHECK(says(6, 1, "Decrease Hitpoints by 56 per tick"));           // Ignite Blood
	CHECK(says(174, 2, "Increase Mana by 4 (L29) to 9 (L64) per tick")); // Clarity
	CHECK(says(833, 3, "Decrease Hitpoints by 11 per tick, 12 more each tick")); // Bond of Sathir
	CHECK(says(215, 1, "Increase Strength by 19, 1 less each tick"));
	CHECK(says(1447, 2, "Increase Maximum Hitpoints by 1100") && says(1447, 4, "Increase AC by 45; NEC WIZ MAG ENC by 60")); // Aegolism
	CHECK(says(1447, 1, "Blocks spells with Maximum Hitpoints of 1100 or less as effect 3"));
	CHECK(says(185, 2, "Decrease Attack Speed by 50%") && says(998, 1, "Increase Attack Speed by 2% (L1) to 50% (L49)"));
	CHECK(says(203, 1, "Cure 1 Poison counter") && says(1071, 3, "Stun for 1m"));
	CHECK(says(530, 1, "Teleport to Northern Plains of Karana") && says(601, 1, "Illusion: Tree"));
	CHECK(says(11, 1, "")); // CHA by nothing: a place kept for how spells stack
	// What's summoned.
	CHECK(says(4, 1, "Summon Item: Waterstone") && says(2532, 2, "Summon Item in Bag: Phantom Leather Skullcap"));
	CHECK(says(58, 1, "Summon Pet: Level 6 Earth Elemental") && says(338, 1, "Summon Undead Pet: Level 1 Skeleton"));
	CHECK(says(1400, 1, "Summon Pet: Level 29, with the looks of a creature in the zone"));
	CHECK(says(682, 1, "Summon Pet: Level 11") && says(2614, 1, "Summon Warder: Level 22"));
	CHECK(says(3285, 1, "Summon 5 Pets for 1m: Level 58 Wolf Elemental"));
	CHECK(says(2866, 1, "Summon Mount: Brown Horse (Run Speed +150%)"));
	CHECK(says(3494, 1, "Summon an Item")); // one the server doesn't have

	const SpellTexts::Spell *strengthen = SpellTexts::Find(40);
	CHECK(strengthen && std::string(strengthen->reach) == "Target: Single<BR>Duration: 12m (L1) to 27m (L6)<BR>Range: 100<BR>");
	CHECK(strengthen && std::string(strengthen->classes) == "Class: SHM (1) ENC (1) BST (15)");
	CHECK(!SpellTexts::Find(0) && !SpellTexts::Find(-1) && !SpellTexts::Find(4000));

	// The client's own spells and formulas agree: every spell is there, and what grows in a simple way
	// (strength to charisma, at the first level and the last) comes to what the client would count.
	const char *dir = std::getenv("MYCLIENT_EQDIR");
	SpellFile spells;
	if (!dir || !spells.Load(std::string(dir) + "/spells_en.txt"))
		return;
	int missing = 0, stats = 0, wrong = 0;
	for (int id = 1; id < 4000; ++id) {
		const SpellInfo *spell = spells.Find(id);
		if (!spell)
			continue;
		missing += SpellTexts::Find(id) == nullptr;
		int first = 255;
		for (uint8_t level : spell->class_levels)
			first = level > 0 && level < first ? level : first;
		first = first > 65 ? 1 : first;
		for (int i = 0; i < 12; ++i) {
			int f = spell->formula[i];
			if (spell->spas[i] < 4 || spell->spas[i] > 10 || spell->base[i] == 0 || f == 107 || f == 108 || f == 120 || f == 122 || f == 123)
				continue;
			++stats;
			std::string text = effect(id, i + 1);
			int from = std::abs(Buffs::Value(*spell, first, i, nullptr)), to = std::abs(Buffs::Value(*spell, 65, i, nullptr));
			std::string want = " by " + std::to_string(from) + (from == to ? "" : " (L" + std::to_string(first) + ") to " + std::to_string(to) + " (L");
			if (size_t at = text.find(want); at == std::string::npos || (from == to && at + want.size() != text.size())) {
				++wrong;
				printf("  %d effect %d: '%s', not '%s'\n", id, i + 1, text.c_str(), want.c_str());
			}
		}
	}
	printf("  %d stat effects against the client's formulas, %d different; %d spells missing\n", stats, wrong, missing);
	CHECK(missing == 0 && stats > 400 && wrong == 0);
}

// The groups of bots kept by name, and calling one together (frontend/bot_groups.h).
TEST(BotGroupsKeepAndGather)
{
	BotGroups groups;
	CHECK(groups.Save("  Dungeon crew ", {"Fern", "Oak"}).empty() && groups.Save("Raid", {"Elm"}).empty());
	CHECK(!groups.Save("", {"Fern"}).empty() && !groups.Save("a|b", {"Fern"}).empty() && !groups.Save("None", {}).empty());
	CHECK(groups.Write() == "Dungeon crew:Fern,Oak|Raid:Elm");
	BotGroups again;
	again.Read(groups.Write());
	CHECK(again.All().size() == 2 && again.Find("dungeon CREW") && again.Find("dungeon crew")->bots.size() == 2);
	CHECK(again.Save("raid", {"Ash"}).empty() && again.All().size() == 2 && again.Find("Raid")->bots[0] == "Ash"); // over it
	BotGroups less = groups;
	CHECK(less.Forget("elm") && less.Write() == "Dungeon crew:Fern,Oak" && less.Forget("Oak") && !less.Forget("Oak") && less.Write() == "Dungeon crew:Fern");
	CHECK(again.Delete("RAID") && !again.Delete("Raid") && again.All().size() == 1);

	std::vector<std::string> did;
	std::set<std::string> members;
	std::string cant;
	BotGather gather;
	BotGather::Host host;
	host.add = [&](const std::string &n) { did.push_back("add " + n); return std::string(); };
	host.come = [&](const std::string &n) { did.push_back("come " + n); return std::string(); };
	host.member = [&](const std::string &n) { return members.count(n) != 0; };
	host.cant_invite = [&] { return cant; };
	host.invite = [&](const std::string &n) { did.push_back("invite " + n); };
	host.say = [&](const std::string &t) { did.push_back("say " + t); };
	gather.SetHost(host);
	auto info = [](const char *name, bool online, uint32_t zone) {
		BotHooks::Info i;
		i.name = name;
		i.online = online;
		i.zone = zone;
		return i;
	};
	auto next = [&](std::vector<BotHooks::Info> bots, uint64_t now) {
		did.clear();
		gather.Frame(bots, 2, now);
		std::string all;
		for (const std::string &d : did)
			all += (all.empty() ? "" : ", ") + d;
		return all;
	};
	// Fern's offline, Oak's in another zone, Elm's here.
	gather.Start({"Fern", "Oak", "Elm"}, true, 1000);
	CHECK(next({info("Fern", false, 0), info("Oak", true, 9), info("Elm", true, 2)}, 1000) == "add Fern, come Oak, come Elm");
	CHECK(next({info("Fern", true, 0), info("Oak", true, 9), info("Elm", true, 2)}, 1250) == "invite Elm");
	// Oak's here too, but one invitation at a time.
	CHECK(next({info("Fern", true, 5), info("Oak", true, 2), info("Elm", true, 2)}, 1500) == "come Fern");
	members.insert("Elm");
	CHECK(next({info("Fern", true, 2), info("Oak", true, 2), info("Elm", true, 2)}, 2000) == "invite Fern"); // in the group's order
	members.insert("Fern");
	CHECK(next({info("Fern", true, 2), info("Oak", true, 2), info("Elm", true, 2)}, 2500) == "invite Oak");
	CHECK(next({info("Oak", true, 2)}, 8000) == "invite Oak"); // no answer
	members.insert("Oak");
	CHECK(next({info("Oak", true, 2)}, 8250).empty() && !gather.Busy());
	// Only invited: whoever isn't here is told of. A full group ends it.
	members.clear();
	gather.Start({"Oak", "Elm"}, false, 9000);
	CHECK(next({info("Oak", true, 9), info("Elm", true, 2)}, 9000).rfind("say Oak isn't in your zone", 0) == 0);
	gather.Start({"Ash"}, false, 20000);
	cant = "full";
	CHECK(next({info("Elm", true, 2), info("Ash", true, 2)}, 20000) == "say full" && !gather.Busy());
	// Just added: invited as it gets here, and not a word when it doesn't, or there's no room.
	gather.Added("ash", 30000);
	CHECK(next({}, 30000).empty() && next({info("Ash", false, 0)}, 31000).empty() && next({info("Ash", true, 9)}, 32000).empty());
	cant.clear();
	CHECK(next({info("Ash", true, 2)}, 40000) == "invite Ash");
	members.insert("Ash");
	CHECK(next({info("Ash", true, 2)}, 40250).empty() && !gather.Busy());
	gather.Added("Oak", 50000);
	CHECK(next({info("Oak", true, 9)}, 50000).empty() && next({info("Oak", true, 9)}, 91000).empty() && !gather.Busy());
	gather.Added("Oak", 100000);
	cant = "full";
	CHECK(next({info("Oak", true, 2)}, 100000).empty() && !gather.Busy());
}

TEST(BotRowsSort)
{
	auto order = [](int column, bool down) {
		std::vector<BotRow> rows = {{{"Oak", "9", "Warrior", "100%"}}, {{"elm", "10", "Cleric", ""}}, {{"Fern", "10", "Druid", "85%"}}};
		SortBotRows(rows, column, down);
		std::string all;
		for (const BotRow &row : rows)
			all += row.cells[0] + " ";
		return all;
	};
	CHECK(order(0, false) == "elm Fern Oak " && order(0, true) == "Oak Fern elm ");
	CHECK(order(1, false) == "Oak elm Fern " && order(1, true) == "elm Fern Oak "); // 9 under 10; the same by name
	CHECK(order(3, false) == "Fern Oak elm " && order(3, true) == "Oak Fern elm "); // no telling: last
	CHECK(order(2, false) == "elm Fern Oak " && order(7, true) == "elm Fern Oak "); // no such column: by name
}

// The bots' brain (bots/brain.h): who does what in a fight.
namespace
{
	BrainSpell GemOf(SpellUse use, int power, int mana = 50)
	{
		static int next = 100;
		BrainSpell s;
		s.spell = ++next;
		s.use = use;
		s.power = power;
		s.mana = mana;
		s.cast_ms = 2000;
		s.range = 200;
		s.ready = true;
		s.name = SpellUseName(use);
		return s;
	}

	BrainMember MemberOf(uint16_t id, const char *name, int class_id, std::vector<BrainSpell> spells = {}, bool ours = true)
	{
		BrainMember m;
		m.id = id;
		m.name = name;
		m.class_id = class_id;
		m.level = 20;
		m.hp = m.max_hp = 1000;
		m.mana = m.max_mana = 1000;
		m.ours = ours;
		m.taunt_ready = class_id == 1;
		m.spells = std::move(spells);
		return m;
	}

	BrainEnemy EnemyOf(uint16_t id, uint16_t hitting, uint64_t now)
	{
		BrainEnemy e;
		e.id = id;
		e.name = "gnoll " + std::to_string(id);
		e.level = 20;
		e.hitting = hitting;
		e.hitting_ms = e.last_ms = now;
		e.first_ms = now - 1000;
		return e;
	}
}

TEST(BrainRunsAGroup)
{
	using Kind = Job::Kind;
	enum : uint16_t { You = 1, War, Clr, Enc, Wiz, A = 50, B };
	auto party = [&](uint64_t now) {
		Picture p;
		p.now_ms = now;
		p.members = {MemberOf(War, "War", 1), MemberOf(Clr, "Clr", 2, {GemOf(SpellUse::Heal, 400)}),
			MemberOf(Enc, "Enc", 14, {GemOf(SpellUse::Mez, 30), GemOf(SpellUse::Slow, 40), GemOf(SpellUse::Nuke, 100)}),
			MemberOf(Wiz, "Wiz", 12, {GemOf(SpellUse::Nuke, 300)}), MemberOf(You, "You", 9, {}, false)};
		return p;
	};
	uint64_t now = 100000;

	// Nothing to fight: nothing to do.
	Brain idle;
	auto jobs = idle.Decide(party(now));
	CHECK(idle.Tank() == War && jobs[War].kind == Kind::None && jobs[Wiz].kind == Kind::None && !jobs[War].fighting);

	// One on the tank: slowed, nuked, tanked.
	Brain brain;
	Picture p = party(now);
	p.enemies = {EnemyOf(A, War, now)};
	jobs = brain.Decide(p);
	CHECK(brain.MainTarget() == A && jobs[War].kind == Kind::Attack && jobs[War].target == A);
	CHECK(jobs[Enc].use == SpellUse::Slow && jobs[Wiz].use == SpellUse::Nuke && jobs[Clr].kind == Kind::None && jobs[Clr].fighting);
	CHECK(jobs.count(You) == 0);
	CHECK(!jobs[War].behind); // it would turn with the tank
	{
		// It's on somebody who isn't the tank: the rest wait, but not once it's well begun.
		Brain early;
		Picture q = party(now);
		q.enemies = {EnemyOf(A, You, now)};
		CHECK(early.Decide(q)[Wiz].kind == Kind::None && early.Tank() == War && early.Decide(q)[Wiz].watch == A);
		q.enemies[0].hp = 90;
		CHECK(early.Decide(q)[Wiz].use == SpellUse::Nuke);
		q.enemies[0] = EnemyOf(A, War, now); // it's only just turned to the tank: they don't leave off for that
		q.enemies[0].hitting_since = now;
		CHECK(early.Decide(q)[Wiz].use == SpellUse::Nuke && Brain().Decide(q)[Wiz].kind == Kind::None);
	}
	{
		// A lifetap costs more for its damage: only for one that's hurt.
		Picture q = party(now);
		q.members[3] = MemberOf(Wiz, "Nec", 11, {GemOf(SpellUse::Nuke, 100, 50), GemOf(SpellUse::Nuke, 90, 60)});
		q.members[3].spells[1].taps = true;
		q.enemies = {EnemyOf(A, War, now)};
		q.enemies[0].hitting_since = now - 9000;
		CHECK(Brain().Decide(q)[Wiz].spell == q.members[3].spells[0].spell);
		q.members[3].hp = 500;
		CHECK(Brain().Decide(q)[Wiz].spell == q.members[3].spells[1].spell);
	}
	{
		Brain melee;
		Picture q = party(now);
		q.members[3] = MemberOf(Wiz, "Rog", 9);
		q.enemies = {EnemyOf(A, War, now)};
		q.enemies[0].hitting_since = now - 9000;
		jobs = melee.Decide(q);
		CHECK(jobs[Wiz].kind == Kind::Attack && jobs[Wiz].behind && !jobs[War].behind);
		q.enemies[0].hitting = Wiz; // it's on them: no use going round
		q.enemies[0].first_ms = now - 60000;
		jobs = melee.Decide(q);
		CHECK(jobs[Wiz].kind == Kind::Attack && !jobs[Wiz].behind);
	}

	// A second, on the wizard: the enchanter mezzes it, the warrior takes it off them, and the first is still the target.
	p.enemies.push_back(EnemyOf(B, Wiz, now));
	jobs = brain.Decide(p);
	CHECK(brain.MainTarget() == A && jobs[Enc].use == SpellUse::Mez && jobs[Enc].target == B);
	CHECK(jobs[War].kind == Kind::Taunt && jobs[War].target == B && jobs[Wiz].hunted);
	// Mezzed: left alone until it's about to wake. Then again.
	p.enemies[1].mezzed_until = now + 20000;
	jobs = brain.Decide(p);
	CHECK(jobs[Enc].use == SpellUse::Slow && jobs[War].kind == Kind::Attack && jobs[War].target == A);
	p.enemies[1].mezzed_until = now + 3000;
	CHECK(brain.Decide(p)[Enc].use == SpellUse::Mez);
	// Over the spell's level, or resisted three times: not tried.
	p.enemies[1].level = 40;
	CHECK(brain.Decide(p)[Enc].use == SpellUse::Slow);
	p.enemies[1].level = 20;
	p.enemies[1].resisted[SpellUse::Mez] = 3;
	CHECK(brain.Decide(p)[Enc].use == SpellUse::Slow);
	// The first one's dead: the mezzed one's next.
	p.enemies.erase(p.enemies.begin());
	CHECK(brain.Decide(p)[War].target == B && brain.MainTarget() == B);

	// The player's orders. Out of the fight, only the healer still has something to do; passive, not even that.
	{
		Brain told;
		p = party(now);
		p.enemies = {EnemyOf(A, War, now)};
		p.members[0].hp = p.members[0].max_hp / 5;
		for (BrainMember &m : p.members)
			m.stance = BotStance::Permissive;
		jobs = told.Decide(p);
		CHECK(told.Tank() == You && jobs[War].kind == Kind::None && jobs[Enc].kind == Kind::None && jobs[Wiz].kind == Kind::None);
		CHECK(jobs[Clr].use == SpellUse::Heal && jobs[Clr].target == War);
		p.members[1].stance = BotStance::Passive;
		CHECK(told.Decide(p)[Clr].kind == Kind::None);
		// Staying far from the fight: no job there, but what comes to it is fought.
		p = party(now);
		p.enemies = {EnemyOf(A, You, now)};
		p.enemies[0].at = p.members[0].at;
		p.members[0].stays = true;
		p.members[0].post = {p.members[0].at.x + 500, p.members[0].at.y, p.members[0].at.z};
		CHECK(Brain().Decide(p)[War].kind == Kind::None);
		p.enemies[0].by_player_ms = now;
		p.enemies.push_back(EnemyOf(B, War, now));
		p.enemies[1].at = p.members[0].post;
		p.members[2].able = false; // nobody to mez it
		jobs = Brain().Decide(p);
		CHECK((jobs[War].kind == Kind::Attack || jobs[War].kind == Kind::Taunt) && jobs[War].target == B);
		// One it can't get to see from where it stays: no spells on that.
		p = party(now);
		p.enemies = {EnemyOf(A, War, now)};
		p.enemies[0].hitting_since = now - 9000;
		CHECK(Brain().Decide(p)[Wiz].use == SpellUse::Nuke);
		p.members[3].blind = A;
		CHECK(p.members[3].id == Wiz && Brain().Decide(p)[Wiz].kind == Kind::None);
	}

	// It isn't on the tank yet: damage waits, and not for ever.
	Brain early;
	p = party(now);
	p.enemies = {EnemyOf(A, Clr, now)};
	jobs = early.Decide(p);
	CHECK(jobs[Wiz].kind == Kind::None && jobs[War].kind == Kind::Taunt);
	p.enemies[0].first_ms = now - 9000;
	CHECK(early.Decide(p)[Wiz].use == SpellUse::Nuke);
	// Nor from the wizard it's on.
	p.enemies[0].hitting = Wiz;
	CHECK(early.Decide(p)[Wiz].kind == Kind::None);

	// Just taunted off the wizard: not yet. A stunned tank's still the tank.
	p.enemies[0].hitting = War;
	p.enemies[0].before = Wiz;
	p.enemies[0].hitting_since = now - 500;
	p.members[0].able = false;
	CHECK(early.Decide(p)[Wiz].kind == Kind::None && early.Tank() == War);
	p.enemies[0].hitting_since = now - 3000;
	CHECK(early.Decide(p)[Wiz].use == SpellUse::Nuke);
	p.members[0].able = true;

	// The player's choice of target wins.
	p.enemies = {EnemyOf(A, War, now), EnemyOf(B, War, now)};
	p.enemies[1].by_player_ms = now - 100;
	CHECK(early.Decide(p)[War].target == B);
	// A warrior who plays tanks for the bots, and the bot's one hits along.
	p.members[4].class_id = 1;
	jobs = early.Decide(p);
	CHECK(early.Tank() == You);

	// What the player ran from stays behind.
	p.enemies = {EnemyOf(A, 0, now)};
	p.enemies[0].at = {1000, 0, 0};
	p.enemies[0].hitting_ms = 0;
	early.Decide(p);
	CHECK(early.MainTarget() == 0);
}

TEST(BrainSharesOutTheHeals)
{
	enum : uint16_t { You = 1, One, Two, War };
	Picture p;
	p.now_ms = 100000;
	p.members = {MemberOf(One, "One", 2, {GemOf(SpellUse::Heal, 500)}), MemberOf(Two, "Two", 2, {GemOf(SpellUse::Heal, 500)}),
		MemberOf(War, "War", 1), MemberOf(You, "You", 9, {}, false)};
	p.members[2].hp = 500;
	Brain brain;
	auto jobs = brain.Decide(p);
	// One heal does: the second healer keeps its mana.
	CHECK((jobs[One].kind == Job::Kind::Cast) != (jobs[Two].kind == Job::Kind::Cast));
	// Two hurt: one each.
	p.members[3].hp = 400;
	jobs = brain.Decide(p);
	CHECK(jobs[One].kind == Job::Kind::Cast && jobs[Two].kind == Job::Kind::Cast && jobs[One].target != jobs[Two].target);
	// One's on its way already.
	p.members[3].hp = 1000;
	p.members[0].casting = true;
	p.members[0].cast_use = SpellUse::Heal;
	p.members[0].cast_target = War;
	p.members[0].cast_power = 500;
	CHECK(brain.Decide(p)[Two].kind == Job::Kind::None);
	// The player heals: the bots only when it's bad.
	p.members[0].casting = false;
	p.members[3].class_id = 2;
	jobs = brain.Decide(p);
	CHECK(jobs[One].kind == Job::Kind::None && jobs[Two].kind == Job::Kind::None);
	p.members[2].hp = 200;
	jobs = brain.Decide(p);
	CHECK(jobs[One].kind == Job::Kind::Cast || jobs[Two].kind == Job::Kind::Cast);
}

// The spells each class has in its gems, from the real spell file.
// Who gets which buff from whom (Brain::Buff), with buffs that take when there's none of the kind.
TEST(BrainBuffsTheParty)
{
	enum : uint16_t { You = 1, War, Clr, Enc, Wiz };
	auto buff = [](int spell, BuffKind kind, int amount, int gem = -1, int mana = 50) {
		BuffSpell b;
		b.spell = spell, b.kind = kind, b.amount = amount, b.gem = gem, b.mana = mana;
		b.ready = gem >= 0;
		b.ticks = 100;
		b.range = 100;
		b.name = std::string(BuffKindName(kind)) + " spell";
		return b;
	};
	enum { Valor = 10, Clarity, Haste, Groups };
	uint64_t now = 100000;
	Picture p;
	p.members = {MemberOf(War, "War", 1), MemberOf(Clr, "Clr", 2, {GemOf(SpellUse::Heal, 400)}), MemberOf(Enc, "Enc", 14),
		MemberOf(Wiz, "Wiz", 12), MemberOf(You, "You", 9, {}, false)};
	for (BrainMember &m : p.members)
		m.buffs_known = true;
	p.members[1].buff_spells = {buff(Valor, BuffKind::Health, 200, 5)};
	p.members[2].buff_spells = {buff(Clarity, BuffKind::Mana, 9), buff(Haste, BuffKind::Haste, 40, 6)};
	Brain brain;
	brain.fit = [](const BrainMember &on, const BuffSpell &b, const BrainMember &) {
		BuffFit f;
		f.lands = true;
		for (const ZoneBuff &old : on.buffs)
			if (old.type != 0 && (old.spell == b.spell || (b.spell == Groups && old.spell == Clarity)))
				f.have = b.amount, f.left = old.duration, f.same = old.spell == b.spell;
		return f;
	};
	auto give = [&](size_t who, int spell, int ticks) {
		for (ZoneBuff &b : p.members[who].buffs)
			if (b.type == 0 || b.spell == spell) {
				b.type = 2, b.spell = static_cast<int16_t>(spell), b.duration = static_cast<int16_t>(ticks);
				return;
			}
	};
	auto decide = [&] { p.now_ms = now += 250; return brain.Decide(p); };

	// Not until the player's stood a while.
	CHECK(decide()[Clr].kind == Job::Kind::None);
	now += 3000;
	auto jobs = decide();
	CHECK(jobs[Clr].use == SpellUse::Buff && jobs[Clr].spell == Valor && jobs[Clr].target == War); // the tank first
	CHECK(jobs[Enc].spell == Haste && jobs[Enc].target == War); // it's in a gem
	give(0, Valor, 100), give(0, Haste, 100);
	jobs = decide();
	CHECK(jobs[Clr].target == You && jobs[Enc].spell == Haste && jobs[Enc].target == You); // a rogue: haste too
	give(4, Valor, 100), give(4, Haste, 100);
	// Then the one that has to be memorized, for those with mana.
	jobs = decide();
	CHECK(jobs[Enc].spell == Clarity && jobs[Enc].gem == -1 && jobs[Enc].target == Clr);
	for (size_t i = 0; i < 5; ++i)
		give(i, Valor, 100), give(i, Clarity, 100);
	CHECK(decide()[Clr].kind == Job::Kind::None && brain.Decide(p)[Enc].kind == Job::Kind::None);
	// Wearing off, and when the player asks.
	give(3, Valor, 5);
	CHECK(decide()[Clr].target == Wiz);
	give(3, Valor, 60);
	CHECK(decide()[Clr].kind == Job::Kind::None);
	brain.TopUp(Clr, now);
	CHECK(decide()[Clr].target == Wiz);
	give(3, Valor, 100);
	CHECK(decide()[Clr].kind == Job::Kind::None);
	// Not on what it keeps for a fight, nor in one; healing first; not when it's told to keep out of it all.
	give(3, Valor, 5);
	p.members[1].mana = p.members[1].max_mana * 41 / 100;
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.members[1].mana = p.members[1].max_mana;
	p.members[1].stance = BotStance::Permissive;
	CHECK(decide()[Clr].use == SpellUse::Buff);
	p.members[1].stance = BotStance::Passive;
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.members[1].stance = BotStance::Active;
	p.members[0].hp = p.members[0].max_hp / 5;
	CHECK(decide()[Clr].use == SpellUse::Heal);
	p.members[0].hp = p.members[0].max_hp;
	p.enemies = {EnemyOf(50, War, now)};
	CHECK(decide()[Clr].use != SpellUse::Buff);
	p.enemies.clear();
	now += 3000;
	decide();
	// It goes off and never shows, twice: given up on, for a while.
	for (int i = 0; i < 2; ++i) {
		CHECK(decide()[Clr].target == Wiz);
		brain.BuffCast(Wiz, Valor, true, now);
		CHECK(decide()[Clr].kind == Job::Kind::None);
		p.members[3].buffs[0] = ZoneBuff();
		now += 3000;
	}
	CHECK(decide()[Clr].kind == Job::Kind::None);
	now += 301000;
	CHECK(decide()[Clr].target == Wiz);
	// The group's: for three or more of it, and not those outside.
	for (BrainMember &m : p.members)
		std::fill(std::begin(m.buffs), std::end(m.buffs), ZoneBuff());
	p.members[1].buff_spells.clear();
	p.members[2].buff_spells = {buff(Clarity, BuffKind::Mana, 9, 5), buff(Groups, BuffKind::Mana, 9, 6)};
	p.members[2].buff_spells[1].group = true;
	p.members[2].group = {"Enc", "Clr"};
	CHECK(decide()[Enc].spell == Clarity);
	p.members[2].group = {"Enc", "Clr", "Wiz", "You"};
	jobs = decide();
	CHECK(jobs[Enc].spell == Groups && jobs[Enc].target == Enc);
}

// A pet's summoned as a buff is cast, and sent at whom we fight.
TEST(BrainLeadsPets)
{
	enum : uint16_t { You = 1, War, Nec, Pet = 30, A = 50, B };
	uint64_t now = 100000;
	Picture p;
	p.members = {MemberOf(War, "War", 1), MemberOf(Nec, "Nec", 11), MemberOf(You, "You", 9, {}, false)};
	BuffSpell bones;
	bones.spell = 338, bones.kind = BuffKind::Pet, bones.mana = 15, bones.self = true, bones.name = "Cavorting Bones";
	p.members[1].buff_spells = {bones};
	for (BrainMember &m : p.members)
		m.buffs_known = true;
	Brain brain;
	brain.fit = [](const BrainMember &, const BuffSpell &, const BrainMember &) { return BuffFit(); };
	auto decide = [&] { p.now_ms = now += 250; return brain.Decide(p); };
	decide();
	now += 3000;
	auto jobs = decide();
	CHECK(jobs[Nec].use == SpellUse::Buff && jobs[Nec].spell == 338 && jobs[Nec].target == Nec && jobs[War].kind == Job::Kind::None);
	// It went off, and there it is: once is enough, and it isn't taken for one that didn't take.
	brain.BuffCast(Nec, 338, true, now);
	p.members[1].pet = Pet;
	now += 3000;
	jobs = decide();
	CHECK(jobs[Nec].kind == Job::Kind::None && jobs[Nec].pet_on == 0 && !jobs[Nec].pet_taunts);
	// In a fight: with the rest, when the tank has it; never at what's mezzed; nor when we're to keep out of it.
	p.enemies = {EnemyOf(A, You, now)};
	CHECK(decide()[Nec].pet_on == 0);
	p.enemies[0] = EnemyOf(A, War, now);
	CHECK(decide()[Nec].pet_on == A && brain.Decide(p)[War].pet_on == 0);
	p.members[1].casting = true;
	CHECK(decide()[Nec].pet_on == A);
	p.members[1].stance = BotStance::Permissive;
	CHECK(decide()[Nec].pet_on == 0);
	p.members[1].stance = BotStance::Active;
	p.enemies[0].mezzed_until = now + 60000;
	CHECK(decide()[Nec].pet_on == 0);
	p.enemies[0].mezzed_until = 0;
	// Staying far from it: at what comes to us.
	p.members[1].stays = true;
	p.enemies[0].at = {400, 0, 0};
	CHECK(decide()[Nec].pet_on == 0);
	p.enemies.push_back(EnemyOf(B, Nec, now));
	CHECK(decide()[Nec].pet_on == B);
	// No warrior: the pet's to have them on itself.
	p.members.erase(p.members.begin());
	CHECK(decide()[Nec].pet_taunts);
}

// Damage over time: worth its mana only on what lives to take it.
TEST(BrainCastsDamageOverTime)
{
	enum : uint16_t { War = 1, Nec, Shm, Enc, A = 50, B };
	uint64_t now = 100000;
	BrainSpell dot = GemOf(SpellUse::Dot, 30, 100), other = GemOf(SpellUse::Dot, 20, 100), nuke = GemOf(SpellUse::Nuke, 150, 100);
	dot.ticks = other.ticks = 10;
	auto party = [&](float lost, int hp) {
		Picture p;
		p.now_ms = now;
		p.members = {MemberOf(War, "War", 1), MemberOf(Nec, "Nec", 11, {dot, other, nuke}), MemberOf(Shm, "Shm", 10, {dot}),
			MemberOf(Enc, "Enc", 14, {GemOf(SpellUse::Mez, 30), GemOf(SpellUse::Root, 60)})};
		p.enemies = {EnemyOf(A, War, now)};
		p.enemies[0].hitting_since = 1;
		p.enemies[0].hp = hp;
		p.enemies[0].lost_per_s = lost;
		return p;
	};
	// Slowly: the strongest first, and each once from whoever it is.
	Picture p = party(1, 90);
	auto jobs = Brain().Decide(p);
	CHECK(jobs[Nec].use == SpellUse::Dot && jobs[Nec].spell == dot.spell && jobs[Shm].spell == dot.spell);
	p.enemies[0].dots = {{dot.spell, Nec, now + 50000}};
	jobs = Brain().Decide(p);
	CHECK(jobs[Nec].spell == other.spell && jobs[Shm].spell == dot.spell);
	p.enemies[0].dots.push_back({other.spell, Nec, now + 50000});
	CHECK(Brain().Decide(p)[Nec].spell == nuke.spell);
	// One on its way counts as there, with what the spells say of each other.
	p = party(1, 90);
	p.members[1].casting = true, p.members[1].cast_use = SpellUse::Dot, p.members[1].cast_target = A, p.members[1].cast_spell = dot.spell;
	Brain picky;
	picky.stacks = [](const std::vector<EnemyDot> &there, int, uint16_t) { return there.empty(); };
	CHECK(picky.Decide(p)[Shm].kind == Job::Kind::None);
	// It dies too soon, or shrugs it off.
	CHECK(Brain().Decide(party(4, 60))[Nec].spell == nuke.spell && Brain().Decide(party(4, 60))[Shm].kind == Job::Kind::None);
	p = party(1, 90);
	p.enemies[0].resisted_dots[dot.spell] = 3;
	CHECK(Brain().Decide(p)[Nec].spell == other.spell);
	// A mez wouldn't hold one that's being hurt.
	p = party(1, 90);
	p.enemies.push_back(EnemyOf(B, Enc, now));
	p.enemies[1].at = {60, 0, 0}; // still on its way
	CHECK(Brain().Decide(p)[Enc].use == SpellUse::Mez);
	p.enemies[1].dots = {{dot.spell, Nec, now + 50000}};
	CHECK(Brain().Decide(p)[Enc].use == SpellUse::Root);
}

TEST(BrainCures)
{
	enum : uint16_t { War = 1, Clr, Enc, A = 50 };
	uint64_t now = 100000;
	Picture p;
	BrainSpell weak = GemOf(SpellUse::Cure, 1001, 20), strong = GemOf(SpellUse::Cure, 1036, 100);
	weak.gem = 4, strong.gem = -1, strong.ready = false;
	p.members = {MemberOf(War, "War", 1), MemberOf(Clr, "Clr", 2, {GemOf(SpellUse::Heal, 400)}), MemberOf(Enc, "Enc", 14)};
	p.members[1].cures = {weak, strong};
	Ailment poison;
	poison.spell = 900, poison.ticks = 20, poison.damage = 20, poison.name = "Venom";
	Brain brain;
	std::string said;
	brain.note = [&](const std::string &what, const std::string &) { said += what + "\n"; };
	brain.casts_to_cure = [&](int cure, const Ailment &a) { return a.spell != 900 ? 0 : cure == weak.spell ? 3 : 1; };
	auto decide = [&] { p.now_ms = now += 2000; return brain.Decide(p); };
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.members[2].ailments = {poison};
	Job job = decide()[Clr];
	CHECK(job.use == SpellUse::Cure && job.target == Enc && job.spell == weak.spell); // it's in a gem
	poison.damage = 50;
	p.members[0].ailments = {poison};
	CHECK(decide()[Clr].target == War);
	// In a fight only what's worth it, from the gems.
	p.enemies = {EnemyOf(A, War, now)};
	CHECK(decide()[Clr].target == War);
	p.members[0].ailments[0].damage = 2;
	p.members[2].ailments.clear();
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.members[0].ailments[0].hinders = true;
	CHECK(decide()[Clr].target == War);
	p.members[1].cures = {strong};
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.enemies.clear();
	p.members[1].mana = p.members[1].max_mana / 5;
	CHECK(decide()[Clr].spell == strong.spell);
	// A heal is more urgent; and one that never takes is left.
	p.members[0].hp = 100;
	CHECK(decide()[Clr].use == SpellUse::Heal);
	p.members[0].hp = 1000;
	int casts = 0;
	for (; casts < 10 && decide()[Clr].use == SpellUse::Cure; ++casts)
		brain.CureCast(War, strong.spell, true, now);
	CHECK(casts == 3 && said.find("no cure for War's Venom") != std::string::npos);
	p.members[0].ailments.clear();
	decide();
	p.members[0].ailments = {poison}; // again
	CHECK(decide()[Clr].use == SpellUse::Cure);
}

TEST(BrainRaisesTheDead)
{
	enum : uint16_t { You = 1, War, Clr, Pal, C1 = 70, C2 };
	uint64_t now = 100000;
	Picture p;
	BrainSpell high = GemOf(SpellUse::Raise, 90, 700), low = GemOf(SpellUse::Raise, 35, 300);
	high.gem = low.gem = -1;
	p.members = {MemberOf(War, "War", 1), MemberOf(Clr, "Clr", 2), MemberOf(Pal, "Pal", 3), MemberOf(You, "You", 9, {}, false)};
	p.members[1].raises = {high}, p.members[2].raises = {low};
	BrainCorpse wizard, you;
	wizard.id = C1, wizard.name = "Wiz", wizard.class_id = 12, wizard.ready = true;
	you.id = C2, you.name = "Gone", you.players = you.ready = true;
	p.corpses = {wizard, you};
	Brain brain;
	auto decide = [&] { p.now_ms = now += 250; return brain.Decide(p); };
	auto jobs = decide();
	CHECK(jobs[Clr].use == SpellUse::Raise && jobs[Clr].target == C2 && jobs[Pal].target == C1); // the player first, by the best
	p.corpses[1].here = true; // walked back already
	CHECK(decide()[Clr].target == C1);
	p.corpses[1].here = false;
	// Not in a fight, nor for one who isn't there to say yes; it saves its mana for it.
	p.enemies = {EnemyOf(50, War, now)};
	CHECK(decide()[Clr].use != SpellUse::Raise);
	p.enemies.clear();
	p.corpses = {wizard};
	p.corpses[0].ready = false;
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.corpses[0].ready = true;
	p.members[1].mana = 600;
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.members[1].mana = 1000;
	CHECK(decide()[Clr].target == C1);
	// Asked, they've a minute; twice, and it's left.
	brain.RaiseCast(C1, true, now);
	jobs = decide();
	CHECK(jobs[Clr].kind == Job::Kind::None && jobs[Pal].kind == Job::Kind::None);
	now += 60000;
	CHECK(decide()[Clr].target == C1);
	brain.RaiseCast(C1, true, now);
	now += 60000;
	CHECK(decide()[Clr].kind == Job::Kind::None);
	brain.RaiseAgain();
	CHECK(decide()[Clr].target == C1);
	CHECK(CorpseOwner("Fernleaf's corpse12") == "Fernleaf" && CorpseOwner("a_gnoll's_corpse3").empty() && CorpseOwner("Fernleaf").empty());
}

TEST(BrainBuffsInAFight)
{
	enum : uint16_t { War = 1, Clr, Shm, Rog, A = 50 };
	auto buff = [](int spell, BuffKind kind, int amount) {
		BuffSpell b;
		b.spell = spell, b.kind = kind, b.amount = amount, b.gem = 5, b.mana = 50, b.ready = true, b.ticks = 20, b.range = 100, b.name = BuffKindName(kind);
		return b;
	};
	uint64_t now = 100000;
	Picture p;
	p.members = {MemberOf(War, "War", 1), MemberOf(Clr, "Clr", 2, {GemOf(SpellUse::Heal, 400)}), MemberOf(Shm, "Shm", 10), MemberOf(Rog, "Rog", 9)};
	for (BrainMember &m : p.members)
		m.buffs_known = true;
	p.members[1].buff_spells = {buff(10, BuffKind::Regrowth, 100)};
	p.members[2].buff_spells = {buff(11, BuffKind::Battle, 100), buff(12, BuffKind::Rune, 300)};
	p.enemies = {EnemyOf(A, War, now)};
	Brain brain;
	brain.fit = [](const BrainMember &on, const BuffSpell &b, const BrainMember &) {
		BuffFit f;
		f.lands = true;
		for (const ZoneBuff &old : on.buffs)
			if (old.type != 0 && old.spell == b.spell)
				f.have = b.amount;
		return f;
	};
	auto decide = [&] { p.now_ms = now += 250; return brain.Decide(p); };
	auto jobs = decide();
	CHECK(jobs[Clr].kind == Job::Kind::None && jobs[Shm].use == SpellUse::Buff && jobs[Shm].spell == 11 && jobs[Shm].target == War && jobs[Shm].fighting);
	p.members[0].buffs[0].type = 2, p.members[0].buffs[0].spell = 11;
	CHECK(decide()[Shm].target == Rog);
	p.members[3].buffs[0].type = 2, p.members[3].buffs[0].spell = 11;
	CHECK(decide()[Shm].kind == Job::Kind::None);
	p.members[0].damage_per_s = 20;
	CHECK(decide()[Shm].spell == 12);
	p.members[2].buff_choices["rune"] = false;
	CHECK(decide()[Shm].kind == Job::Kind::None);
	p.members[0].hp = 850; // not enough for a heal
	CHECK(decide()[Clr].use == SpellUse::Buff && brain.Decide(p)[Clr].spell == 10);
	p.members[0].hp = 100;
	CHECK(decide()[Clr].use == SpellUse::Heal);
	p.members[0].hp = 850;
	p.enemies[0].hp = 10; // it's as good as over
	CHECK(decide()[Clr].kind == Job::Kind::None);
}

// /bot buffs: who casts what, and the resists.
TEST(BrainMindsWhoCastsWhat)
{
	enum : uint16_t { War = 1, Clr, Shm, Wiz };
	auto buff = [](int spell, BuffKind kind, int amount) {
		BuffSpell b;
		b.spell = spell, b.kind = kind, b.amount = amount, b.gem = 5, b.mana = 50, b.ready = true, b.ticks = 100, b.range = 100, b.name = BuffKindName(kind);
		return b;
	};
	uint64_t now = 100000;
	Picture p;
	p.members = {MemberOf(War, "War", 1), MemberOf(Clr, "Clr", 2), MemberOf(Shm, "Shm", 10), MemberOf(Wiz, "Wiz", 12)};
	for (BrainMember &m : p.members)
		m.buffs_known = true;
	p.members[1].buff_spells = {buff(10, BuffKind::Health, 200)};
	p.members[2].buff_spells = {buff(11, BuffKind::Health, 100)};
	Brain brain;
	brain.fit = [&](const BrainMember &on, const BuffSpell &b, const BrainMember &) {
		BuffFit f;
		f.lands = true;
		for (const ZoneBuff &old : on.buffs)
			if (old.type != 0 && old.spell == b.spell)
				f.have = b.amount, f.left = 100, f.same = true;
		return f;
	};
	auto decide = [&] { p.now_ms = now += 250; return brain.Decide(p); };
	decide();
	now += 3000;
	auto jobs = decide();
	CHECK(jobs[Clr].spell == 10 && jobs[Shm].kind == Job::Kind::None); // whoever does it best
	p.members[1].buff_choices["health"] = false;
	jobs = decide();
	CHECK(jobs[Clr].kind == Job::Kind::None && jobs[Shm].spell == 11);
	p.members[1].buff_choices.clear();
	p.members[2].buff_choices["health"] = true;
	jobs = decide();
	CHECK(jobs[Clr].kind == Job::Kind::None && jobs[Shm].spell == 11);
	// A resist: the tank's once it's called for, or everyone's when they're told.
	p.members[1].buff_spells = {buff(12, BuffKind::ResistFire, 30)};
	p.members[2].buff_spells.clear();
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.thrown[1] = true;
	CHECK(decide()[Clr].spell == 12 && brain.Decide(p)[Clr].target == War);
	p.members[0].buffs[0].type = 2, p.members[0].buffs[0].spell = 12;
	CHECK(decide()[Clr].kind == Job::Kind::None);
	p.thrown[1] = false;
	p.members[1].buff_choices["resist fire"] = true;
	CHECK(decide()[Clr].spell == 12);

	std::map<std::string, BotOrders> orders = ReadBuffChoices("Clr:haste=0:resist fire=1,Shm:nonsense=1:rune=2,Enc:rune=1");
	CHECK(orders.size() == 2 && orders["Clr"].buffs.size() == 2 && !orders["Clr"].buffs["haste"] && orders["Enc"].buffs["rune"]);
	CHECK(WriteBuffChoices(orders) == "Clr:haste=0:resist fire=1,Enc:rune=1");
	for (int k = 1; k <= static_cast<int>(LastBuffKind); ++k)
		CHECK(BuffKindNamed(BuffKindName(static_cast<BuffKind>(k))) == static_cast<BuffKind>(k));
}

// Cures, damage over time and resurrections as the spell file has them, by the zone's rules.
TEST(AilmentsFromTheSpellFile)
{
	const char *dir = std::getenv("MYCLIENT_EQDIR");
	SpellFile spells;
	if (!dir || !spells.Load(std::string(dir) + "/spells_en.txt"))
		return;
	auto use = [&](int id) { return UseOf(*spells.Find(id), 60); };
	CHECK(use(436) == SpellUse::Dot && PowerOf(*spells.Find(436), 60) == 146 && use(392) == SpellUse::Raise && PowerOf(*spells.Find(392), 60) == 90);
	CHECK(use(203) == SpellUse::Cure && use(98) == SpellUse::Cure && use(13) == SpellUse::Heal && use(1526) == SpellUse::None);
	CHECK(CuresWhat(*spells.Find(203)) == CuresPoison && CuresWhat(*spells.Find(98)) == CuresDisease);
	// Envenomed Bolt has 10 counters in its first place: a weak cure can't touch them, Abolish Poison takes them at once.
	CHECK(CastsToCure(*spells.Find(203), *spells.Find(436), 50) == 0 && CastsToCure(*spells.Find(97), *spells.Find(436), 50) == 1);
	CHECK(CastsToCure(*spells.Find(98), *spells.Find(436), 50) == 0);
	ZoneBuff buffs[ZoneProfile::BuffSlots];
	buffs[3].type = 2, buffs[3].spell = 436, buffs[3].level = 50, buffs[3].duration = 6;
	buffs[4].type = 2, buffs[4].spell = 278, buffs[4].level = 50, buffs[4].duration = 90;
	const std::vector<Ailment> ailments = AilmentsOf(spells, buffs);
	CHECK(ailments.size() == 1 && ailments[0].damage == 146 && ailments[0].ticks == 6 && !ailments[0].hinders);
	// The same from two of us, not twice from one; and two of the Darkness line slow it down alike.
	const SpellInfo *bolt = spells.Find(436), *engulfing = nullptr, *dooming = nullptr;
	for (int id = 1; id < 4000; ++id)
		if (const SpellInfo *spell = spells.Find(id)) {
			engulfing = spell->name == "Engulfing Darkness" ? spell : engulfing;
			dooming = spell->name == "Dooming Darkness" ? spell : dooming;
		}
	CHECK(DotsStack(*bolt, *bolt, false) && !DotsStack(*bolt, *bolt, true));
	CHECK(engulfing && dooming && !DotsStack(*engulfing, *dooming, true) && DotsStack(*bolt, *dooming, true) && !DotsStack(*dooming, *dooming, false));
}

// The real spells: what each is, what stacks, and that casting for everyone comes to an end.
TEST(BuffsFromTheSpellFile)
{
	const char *dir = std::getenv("MYCLIENT_EQDIR");
	SpellFile spells;
	if (!dir || !spells.Load(std::string(dir) + "/spells_en.txt"))
		return;
	auto kind = [&](int id) { return BuffKindOf(*spells.Find(id), 60); };
	CHECK(kind(312) == BuffKind::Health && kind(488) == BuffKind::Symbol && kind(19) == BuffKind::Armor && kind(174) == BuffKind::Mana);
	CHECK(kind(171) == BuffKind::Haste && kind(159) == BuffKind::Strength && kind(157) == BuffKind::Dexterity && kind(356) == BuffKind::DamageShield);
	CHECK(kind(278) == BuffKind::Speed && kind(67) == BuffKind::SelfShield && kind(1447) == BuffKind::Health);
	CHECK(kind(484) == BuffKind::Rune && kind(1598) == BuffKind::Battle && kind(1444) == BuffKind::Regrowth);
	CHECK(kind(224) == BuffKind::ResistFire && kind(61) == BuffKind::ResistCold && kind(228) == BuffKind::ResistMagic);
	for (int id : {582, 42, 261, 86, 210, 208, 47, 1576, 207}) // illusions, lulls, what's for a moment...
		CHECK(kind(id) == BuffKind::None);
	for (int id : {338, 443, 316, 1404, 1678, 164, 1475, 2612, 2632})
		CHECK(kind(id) == BuffKind::Pet);
	for (int id : {285, 3034, 1721, 1722, 1679, 1770, 2560}) // animations, what doesn't stay, familiars
		CHECK(kind(id) == BuffKind::None);
	auto pet = [&](int cls, int level) {
		std::vector<const SpellInfo *> k;
		for (int id = 1; id < 4000; ++id)
			if (const SpellInfo *spell = spells.Find(id))
				k.push_back(spell);
		for (const BuffSpell &b : ChooseBuffs(k, cls, level, [](const SpellInfo &) { return true; }))
			if (b.kind == BuffKind::Pet)
				return b.spell;
		return 0;
	};
	CHECK(pet(11, 1) == 338 && pet(11, 20) == 440 && pet(11, 60) == 1623 && pet(5, 9) == 491 && pet(5, 8) == 0);
	CHECK(pet(13, 4) == 315 && pet(13, 57) == 1675 && pet(15, 9) == 2612 && pet(14, 60) == 0 && pet(2, 60) == 0);
	CHECK(OnlyHelpsAPet(6361) && !OnlyHelpsAPet(13073));
	CHECK(spells.Find(488)->components[0] == 10028 && spells.Find(488)->component_counts[0] == 1 && spells.Find(278)->zone_type == 1);
	auto known = [&](int cls, int level) {
		std::vector<const SpellInfo *> k;
		for (int id = 1; id < 4000; ++id)
			if (const SpellInfo *spell = spells.Find(id); spell && spell->ClassLevel(cls) <= level && spell->mana > 0)
				k.push_back(spell);
		return k;
	};
	// What the Buffs page has: one for each and one for the group, and why not the better one, or any.
	auto listed = [&](int cls, int level, const char *of, const std::function<std::string(const SpellInfo &)> &why_not) {
		for (const BotHooks::Buff &b : ListBuffs(known(cls, level), cls, level, why_not))
			if (b.kind == of)
				return b;
		return BotHooks::Buff();
	};
	auto no_reagents = [](const SpellInfo &s) { return s.components[0] > 0 ? "needs " + ReagentName(s.components[0]) : std::string(); };
	auto indoors = [](const SpellInfo &s) { return s.zone_type == 1 ? std::string("outdoors only") : std::string(); };
	const BotHooks::Buff heroism = listed(2, 59, "health", no_reagents), symbol = listed(2, 59, "more health", no_reagents);
	CHECK(heroism.can && heroism.one == "Heroism (Temperance, needs Peridot)" && heroism.group == "Heroic Bond");
	CHECK(!symbol.can && symbol.one == "Symbol of Marzin (needs Peridot)");
	CHECK(listed(2, 60, "health", no_reagents).one == "Heroism (Aegolism, needs Peridot)");
	const BotHooks::Buff wolf = listed(6, 50, "run speed", indoors);
	CHECK(!wolf.can && wolf.one == "Spirit of Wolf (outdoors only)" && listed(6, 50, "run speed", no_reagents).can);
	CHECK(ListBuffs(known(1, 60), 1, 60, no_reagents).empty()); // a warrior isn't on it
	CHECK(BuffTitle("heal over time") == "Heal over Time" && BuffTitle("resist fire") == "Resist Fire" && BuffTitle("armor") == "Armor");
	auto free = [](const SpellInfo &s) { return s.components[0] <= 0; };
	const bool show = std::getenv("MYCLIENT_SHOW_GEMS") != nullptr;
	for (int level : {5, 12, 20, 34, 50, 60})
		for (int with : {0, 1, 2}) { // reagents, and every resist called for
			const bool carried = with != 0;
			// Every class that buffs, casting on each other until there's nothing left to do.
			std::vector<int> classes = {1, 2, 14, 10, 6, 13, 12};
			Picture p;
			p.now_ms = 100000;
			p.thrown.fill(with == 2);
			for (size_t i = 0; i < classes.size(); ++i) {
				BrainMember m = MemberOf(static_cast<uint16_t>(i + 1), ClassName(static_cast<uint8_t>(classes[i])), classes[i]);
				m.level = level;
				m.buffs_known = true;
				m.buff_spells = ChooseBuffs(known(classes[i], level), classes[i], level, [&](const SpellInfo &s) { return carried || free(s); });
				for (BuffSpell &b : m.buff_spells)
					b.range = 200;
				for (int c : classes)
					m.group.insert(ClassName(static_cast<uint8_t>(c)));
				m.mana = m.max_mana = 5000;
				p.members.push_back(m);
			}
			Brain brain;
			brain.fit = [&](const BrainMember &on, const BuffSpell &b, const BrainMember &by) { return FitBuff(spells, on.buffs, b, by.level, by.class_id); };
			int casts = 0;
			bool busy = true;
			for (int round = 0; round < 200 && busy; ++round) {
				p.now_ms += 3000;
				busy = false;
				auto jobs = brain.Decide(p);
				for (BrainMember &by : p.members) {
					const Job &job = jobs[by.id];
					if (job.use != SpellUse::Buff)
						continue;
					busy = true;
					++casts;
					const SpellInfo &spell = *spells.Find(job.spell);
					if (BuffKindOf(spell, by.level) == BuffKind::Pet) {
						by.pet = 100;
						continue;
					}
					for (BrainMember &on : p.members)
						if (on.id == job.target || spell.target_type == 3 || spell.target_type == 41)
							if (int slot = Buffs::WouldTake(spells, on.buffs, job.spell, by.level, by.class_id); slot >= 0) {
								on.buffs[slot] = ZoneBuff();
								on.buffs[slot].type = 2;
								on.buffs[slot].level = static_cast<uint8_t>(by.level);
								on.buffs[slot].spell = static_cast<int16_t>(job.spell);
								on.buffs[slot].duration = 1000;
							}
				}
			}
			CHECK(!busy && casts > 0 && casts < (with == 2 ? 130 : 90));
			if (show)
				for (const BrainMember &m : p.members) {
					printf("%d%s %s (%d casts):", level, carried ? " with reagents" : "", m.name.c_str(), casts);
					for (const ZoneBuff &b : m.buffs)
						if (b.type != 0)
							printf(" %s,", spells.Find(b.spell)->name.c_str());
					printf("\n");
				}
		}
}

TEST(GemsForEachClass)
{
	const char *dir = std::getenv("MYCLIENT_EQDIR");
	SpellFile spells;
	if (!dir || !spells.Load(std::string(dir) + "/spells_en.txt"))
		return;
	CHECK(UseOf(*spells.Find(341), 1) == SpellUse::Nuke && PowerOf(*spells.Find(341), 1) > 0 && Taps(*spells.Find(341))); // Lifetap
	for (int cls : {2, 14, 12, 10, 6, 11})
		for (int level : {1, 4, 12, 20, 34, 50, 60}) {
			std::vector<const SpellInfo *> known;
			for (int id = 1; id < 4000; ++id)
				if (const SpellInfo *spell = spells.Find(id); spell && spell->ClassLevel(cls) <= level)
					known.push_back(spell);
			std::vector<int> gems = ChooseGems(known, cls, level);
			CHECK((!gems.empty() || (cls == 14 && level == 1)) && gems.size() <= static_cast<size_t>(MostGems)); // an enchanter starts with none of these
			if (std::getenv("MYCLIENT_SHOW_GEMS")) {
				printf("%s %d:", ClassName(static_cast<uint8_t>(cls)), level);
				for (int id : gems)
					printf(" %s (%s %d),", spells.Find(id)->name.c_str(), SpellUseName(UseOf(*spells.Find(id), level)), PowerOf(*spells.Find(id), level));
				printf("\n");
			}
			if (cls == 14 && level >= 20)
				CHECK(UseOf(*spells.Find(gems[0]), level) == SpellUse::Mez && PowerOf(*spells.Find(gems[0]), level) > 0);
		}
}

// A bot's raid, kept as the raid module keeps the player's (raid_state.h).
TEST(RaidStateFollowsTheRaid)
{
	RaidState raid;
	ZoneRaid r;
	r.action = 6;
	r.raid_id = 7;
	r.leader = "Warrior";
	r.members.resize(2);
	r.members[0].name = "Warrior", r.members[0].level = 20, r.members[0].group = 0, r.members[0].group_leader = true;
	r.members[1].name = "Cleric", r.members[1].level = 10, r.members[1].group = 0;
	raid.Apply(r, "Cleric");
	CHECK(raid.InRaid() && raid.count == 2 && !raid.leading && raid.raid_id == 7 && raid.level_sum == 30);
	r = ZoneRaid();
	r.name = "Druid", r.level = 6, r.param = 1, r.group_leader = true; // 0: joined
	raid.Apply(r, "Cleric");
	CHECK(raid.count == 3 && raid.Find("druid") == 2 && raid.members[2].group == 1);
	r.action = 3, r.param = 0;
	raid.Apply(r, "Cleric");
	r.action = 13;
	raid.Apply(r, "Cleric");
	CHECK(raid.members[2].group == 0 && raid.members[2].group_leader && !raid.members[0].group_leader);
	r.action = 0x14, r.name = "Cleric";
	raid.Apply(r, "Cleric");
	CHECK(raid.leading && raid.leader == "Cleric");
	r.action = 0x16, r.param = 3;
	raid.Apply(r, "Cleric");
	r.action = 0x17, r.name = "Druid";
	raid.Apply(r, "Cleric");
	CHECK(raid.loot_type == 3 && raid.looters[0] == "Druid");
	r.action = 1, r.name = "Warrior";
	raid.Apply(r, "Cleric");
	CHECK(raid.count == 2 && raid.level_sum == 16 && raid.Find("Warrior") == -1);

	// Into the module and out again, as it was.
	Raid module;
	module.Restore(raid);
	CHECK(module.InRaid() && module.Leading() && module.Count() == 2 && module.IsRaidMember("Druid"));
	RaidState back = module.Save();
	CHECK(back.count == 2 && back.leading && back.looters[0] == "Druid" && back.raid_id == 7);
	r.name = "Cleric"; // us
	raid.Apply(r, "Cleric");
	CHECK(!raid.InRaid() && raid.count == 0);
}

// Whom the bots follow when the game runs them, and a switch with nobody there.
TEST(PartyFollowsThePlayer)
{
	Party party(nullptr, [](const std::string &, const std::string &) {});
	BotAccount account;
	account.character = "Botcleric";
	party.AddBot(account);
	CHECK(party.Find("botCLERIC") != nullptr && party.Find("Bot") == nullptr);
	ZoneSession zone;
	zone.EditProfile().name = "Warrior";
	CharacterState state;
	state.user = "me";
	CHECK(!party.Swap("Nobody", zone, state, 0).empty());
	CHECK(!party.Swap("Botcleric", zone, state, 0).empty()); // not in a zone
	CHECK(zone.Profile().name == "Warrior" && state.user == "me");
	party.DropFinished(); // never started: gone
	CHECK(party.Bots().empty());
}

// A room 200 across with a wall over the middle of it, x 0, that has a gap at one end (y 80 to 100).
static std::vector<Place> WalledRoom()
{
	std::vector<Place> corners;
	auto quad = [&](Place a, Place b, Place c, Place d) {
		for (const Place &p : {a, b, c, a, c, d})
			corners.push_back(p);
	};
	quad({-100, -100, 0}, {100, -100, 0}, {100, 100, 0}, {-100, 100, 0});
	quad({0, -100, 0}, {0, 80, 0}, {0, 80, 20}, {0, -100, 20});
	return corners;
}

// A .map file of these triangles (version 1: nothing packed).
static std::string MapFile(const std::vector<Place> &corners)
{
	std::string bytes;
	auto put = [&](const auto &value) { bytes.append(reinterpret_cast<const char *>(&value), sizeof(value)); };
	put(uint32_t(0x01000000));
	put(static_cast<uint32_t>(corners.size() / 3));
	put(uint16_t(0));
	put(uint32_t(0));
	for (size_t i = 0; i < corners.size(); ++i) {
		put(corners[i].x), put(corners[i].y), put(corners[i].z);
		if (i % 3 == 2)
			for (int n = 0; n < 4; ++n)
				put(0.0f);
	}
	return bytes;
}

// A .path file: places, and pairs of them that are next to each other.
static std::string PathFile(const std::vector<Place> &places, const std::vector<std::pair<int, int>> &pairs)
{
	std::string bytes = "EQEMUPATH";
	auto put = [&](const auto &value) { bytes.append(reinterpret_cast<const char *>(&value), sizeof(value)); };
	put(uint32_t(2));
	put(static_cast<uint32_t>(places.size()));
	for (size_t i = 0; i < places.size(); ++i) {
		put(static_cast<uint16_t>(i));
		put(places[i].x), put(places[i].y), put(places[i].z), put(0.0f);
		int used = 0;
		auto next = [&](int to, float far) {
			put(static_cast<int16_t>(to)), put(far), put(uint8_t(0)), put(int16_t(-1));
			++used;
		};
		for (const auto &[a, b] : pairs)
			if (a == static_cast<int>(i) || b == static_cast<int>(i))
				next(a == static_cast<int>(i) ? b : a, 1);
		while (used < 50)
			next(-1, 0);
	}
	return bytes;
}

TEST(WallsAndFloors)
{
	ZoneWalls walls;
	walls.Build(WalledRoom());
	CHECK(walls.Triangles() == 4);
	CHECK(!walls.Clear({-10, 0, 5}, {10, 0, 5}) && !walls.Clear({10, 0, 5}, {-10, 0, 5})); // from either side
	CHECK(walls.Clear({-10, 90, 5}, {10, 90, 5}) && walls.Clear({-10, 0, 25}, {10, 0, 25})); // the gap, and over it
	float z = 5;
	CHECK(walls.Floor({50, 50, 4}, 1, 10, z) && std::fabs(z) < 0.01f);
	CHECK(!walls.Floor({50, 50, 14}, 1, 10, z) && !walls.Floor({500, 50, 4}, 1, 10, z));
	std::vector<Place> steps;
	CHECK(walls.CanWalk({-50, 90, 0}, {50, 90, 0}, &steps) && steps.size() == 25 && std::fabs(steps.back().x - 50) < 0.01f);
	CHECK(!walls.CanWalk({-50, 0, 0}, {50, 0, 0}));  // the wall
	CHECK(!walls.CanWalk({50, 0, 0}, {150, 0, 0})); // off the edge
	std::string error;
	CHECK(!walls.Load((TempDir() / "nowhere.map").string(), error) && !error.empty());
	error.clear();
	CHECK(!walls.Load(WriteTemp("short.map", MapFile(WalledRoom()).substr(0, 60)), error) && !error.empty());
}

TEST(BotsWalkOverHills)
{
	// A ridge 10 high across the way, 20 to each side of x 0.
	ZoneWalls hill;
	auto side = [](float x0, float z0, float x1, float z1) {
		return std::vector<Place>{{x0, -50, z0}, {x1, -50, z1}, {x1, 50, z1}, {x0, -50, z0}, {x1, 50, z1}, {x0, 50, z0}};
	};
	std::vector<Place> corners = side(-60, 0, -20, 0);
	for (const auto &more : {side(-20, 0, 0, 10), side(0, 10, 20, 0), side(20, 0, 60, 0)})
		corners.insert(corners.end(), more.begin(), more.end());
	hill.Build(corners);
	auto deepest = [&](bool raised) {
		Walker bot;
		bot.at = {-40, 0, 0};
		float under = 0;
		for (int i = 0; i < 200 && FlatDistance(bot.at, {40, 0, 0}) > 2; ++i) {
			bot.Step({40, 0, 0}, 0.7f, 50);
			if (raised)
				hill.Raise(bot.at, 4);
			if (float z = 0; hill.Floor(bot.at, 20, 0, z))
				under = std::max(under, z - bot.at.z);
		}
		return under;
	};
	CHECK(deepest(false) > 8 && deepest(true) < 0.01f);
	Place swimmer = {0, 0, 30}, below = {0, 0, 2};
	hill.Raise(swimmer, 4);
	hill.Raise(below, 4);
	CHECK(swimmer.z == 30 && below.z == 2); // neither down to it, nor up from far under
}

TEST(RoutesGoRoundWalls)
{
	const std::string dir = TempDir().string();
	const float body = 3.75f;
	WriteTemp("room.map", MapFile(WalledRoom()));
	std::string error;
	CHECK(!ZoneRoutes::Load(dir, "room", error) && !error.empty()); // no .path or .nav
	WriteTemp("room.path", PathFile({{-50, 0, 3}, {-20, 90, 3}, {20, 90, 3}, {50, 0, 3}, {90, -90, 3}}, {{0, 1}, {1, 2}, {2, 3}, {3, 4}}));
	auto routes = ZoneRoutes::Load(dir, "room", error);
	CHECK(routes != nullptr);
	if (!routes)
		return;
	auto through = [&](const RoutePlan &plan, Place from) {
		for (const Place &p : plan.places) {
			if (!routes->Sees(from, p))
				return true;
			from = p;
		}
		return false;
	};
	const Place left = {-60, -10, body}, right = {60, -10, body};
	RoutePlan plan = routes->Find(left, {-20, 40, body}, body);
	CHECK(plan.kind == RoutePlan::Kind::Straight && std::fabs(plan.places.back().y - 40) < 0.01f);
	plan = routes->Find(left, right, body);
	CHECK(plan.kind == RoutePlan::Kind::Round && !through(plan, left));
	CHECK(plan.places.back().x == right.x && std::fabs(plan.places[plan.places.size() / 2].z - body) < 0.1f);
	CHECK(routes->Find(left, {500, 0, body}, body).kind == RoutePlan::Kind::None);

	// A file whose places on the two sides aren't joined: felt out over the floor.
	WriteTemp("gap.map", MapFile(WalledRoom()));
	WriteTemp("gap.path", PathFile({{-50, 0, 3}, {-20, 60, 3}, {20, 60, 3}, {50, 0, 3}}, {{0, 1}, {2, 3}}));
	auto gap = ZoneRoutes::Load(dir, "gap", error);
	CHECK(gap != nullptr);
	if (gap) {
		plan = gap->Find(left, right, body);
		CHECK(plan.kind == RoutePlan::Kind::Round && !through(plan, left));
	}

	// Where the way comes into sight, and whether that's near enough.
	{
		RouteWalk way;
		way.Next(routes.get(), left, right, body, 1000);
		auto anywhere = [](const Place &) { return true; };
		auto sees = [&](const Place &at) { return routes->Sees(at, right); };
		CHECK(!routes->Sees(left, right) && way.Leads(left, 500, anywhere, sees));
		CHECK(!way.Leads(left, 5, anywhere, sees));
		CHECK(!way.Leads(left, 500, [&](const Place &at) { return Distance(at, left) < 5; }, sees));
	}

	// Walked, after somebody who's walking too, and never through the wall.
	RouteWalk walk;
	Walker bot;
	bot.at = left;
	Place goal = right;
	bool walled = false;
	uint64_t ms = 1000;
	for (; ms < 21000 && FlatDistance(bot.at, goal) > 8; ms += 50) {
		if (goal.x > 20)
			goal.y -= 0.3f, goal.x -= 0.2f;
		const Place before = bot.at;
		bot.Step(walk.Next(routes.get(), bot.at, goal, body, ms), 0.7f, 50);
		walled |= !routes->Sees(before, bot.at);
	}
	CHECK(FlatDistance(bot.at, goal) <= 8 && !walled);
	CHECK(walk.Next(nullptr, left, right, body, ms).x == right.x); // no maps: straight there

	// Read on a thread of its own, by the zone's number.
	WriteTemp("qeynos.map", MapFile(WalledRoom()));
	WriteTemp("qeynos.path", PathFile({{-50, 0, 3}}, {}));
	std::string said;
	ZoneMaps maps([&](const std::string &line) { said += line + "\n"; });
	const uint32_t qeynos = ZoneIdFromShortName("qeynos"), freeport = ZoneIdFromShortName("freportw");
	maps.Use({qeynos}, 1000);
	CHECK(!maps.Reading() && maps.In(qeynos) == nullptr); // no folder
	maps.SetDir(dir);
	uint64_t now = 1000;
	do
		maps.Use({qeynos, freeport}, now++);
	while (maps.Reading());
	CHECK(maps.In(qeynos) != nullptr && maps.In(freeport) == nullptr && said.find("no routes in freportw") != std::string::npos);
	maps.Use({freeport}, now + 30000);
	CHECK(maps.In(qeynos) != nullptr);
	maps.Use({freeport}, now + 70000);
	CHECK(maps.In(qeynos) == nullptr);
}

TEST(TrailKnowsHowFarOffWeAre)
{
	Trail trail;
	CHECK(std::fabs(trail.Away({3, 0, 0}, {0, 0, 0}) - 3) < 0.01f);
	trail.Add({0, 0, 0});
	trail.Add({40, 0, 0});
	CHECK(std::fabs(trail.Away({20, 5, 0}, {80, 0, 0}) - 5) < 0.01f); // between two places
	CHECK(std::fabs(trail.Away({60, 0, 30}, {80, 0, 0}) - 30) < 0.01f);
}

TEST(MeleeGoesRoundBehind)
{
	CHECK(OffFront({0, 0, 0}, 0, {0, 10, 0}) < 0.1f && std::fabs(OffFront({0, 0, 0}, 0, {0, -10, 0}) - 180) < 0.1f);
	CHECK(std::fabs(OffFront({0, 0, 0}, 500, {10, 0, 0}) - OffFront({0, 0, 0}, 500 - 512, {10, 0, 0})) < 0.1f);

	auto anywhere = [](const Place &, const Place &) { return true; };
	Flank::Enemy enemy{1, {0, 0, 0}, 0, false}; // it faces +y
	uint64_t ms = 1000;
	float nearest = 100;
	auto walk = [&](Flank &flank, Walker &bot, const Flank::CanWalk &can_walk, uint64_t for_ms) {
		nearest = 100;
		for (uint64_t until = ms + for_ms; ms < until; ms += 50) {
			if (auto step = flank.Next(enemy, bot.at, can_walk, ms))
				bot.Step(step->to, step->last ? std::clamp(FlatDistance(bot.at, step->to) * 0.08f, 0.2f, 0.7f) : 0.7f, 50);
			else
				bot.Coast(50);
			nearest = std::min(nearest, FlatDistance(bot.at, enemy.at));
		}
	};
	auto off = [&](const Walker &bot) { return OffFront(enemy.at, enemy.heading, bot.at); };

	// From far in front: round it, not through it, and there it stays.
	Flank flank;
	Walker bot;
	bot.at = {0, 60, 0};
	walk(flank, bot, anywhere, 5000);
	CHECK(off(bot) > 150 && nearest > 3 && FlatDistance(bot.at, enemy.at) < 10 && !flank.Going());
	const Place there = bot.at;
	enemy.heading = 40; // it turns a little: we don't
	walk(flank, bot, anywhere, 3000);
	CHECK(FlatDistance(bot.at, there) < 0.1f);
	enemy.heading = 256; // right round, for a moment
	CHECK(!flank.Next(enemy, bot.at, anywhere, ms) && !flank.Next(enemy, bot.at, anywhere, ms + 400));
	enemy.heading = 0;
	CHECK(!flank.Next(enemy, bot.at, anywhere, ms + 450));
	enemy.heading = 256; // for good
	walk(flank, bot, anywhere, 4000);
	CHECK(off(bot) > 150 && nearest > 3);
	enemy.moving = true; // we go after it
	enemy.heading = 0;
	CHECK(!flank.Next(enemy, bot.at, anywhere, ms));

	// Its back to a wall: to its side, no further, and no going to and fro.
	enemy = {2, {0, 0, 0}, 0, false};
	auto walled = [](const Place &from, const Place &to) { return from.y > -3 && to.y > -3; };
	bot.at = {3, 9, 0};
	walk(flank, bot, walled, 4000);
	CHECK(off(bot) > 60 && off(bot) < 115 && bot.at.y > -4 && !flank.Going());
	const Place side = bot.at;
	walk(flank, bot, walled, 5000);
	CHECK(FlatDistance(bot.at, side) < 0.1f);
	// No room at all: from where we are.
	enemy.id = 3;
	bot.at = {0, 8, 0};
	CHECK(!flank.Next(enemy, bot.at, [](const Place &, const Place &) { return false; }, ms));

	// It turns with us: we leave off, for a while.
	enemy.id = 4;
	int still = 0;
	for (int i = 0; i < 200; ++i, ms += 50) {
		enemy.heading = HeadingTo(enemy.at, bot.at);
		if (auto step = flank.Next(enemy, bot.at, anywhere, ms))
			bot.Step(step->to, 0.7f, 50);
		else {
			bot.Coast(50);
			++still;
		}
	}
	CHECK(still >= 60);
}

TEST(StrikesAreTheBestForTheirTime)
{
	using namespace Strikes;
	std::map<int, int> known;
	auto best = [&](int class_id, int level, auto &&change) {
		Striker who;
		who.class_id = class_id;
		who.level = level;
		who.skill = [&](int skill) { auto it = known.find(skill); return it != known.end() ? it->second : 0; };
		change(who);
		return Best(who).skill;
	};
	auto as_is = [](Striker &) {};
	auto shield = [](Striker &who) { who.bashes = true, who.shield_ac = 15; };
	auto big = [](Striker &who) { who.big = true; };

	// A monk's, as it learns them: they're all on the one timer.
	known = {{Kick, 10}};
	CHECK(best(7, 1, as_is) == Kick);
	known = {{Kick, 30}, {RoundKick, 30}};
	CHECK(best(7, 5, as_is) == RoundKick);
	known[TigerClaw] = known[EagleStrike] = known[Kick] = known[RoundKick] = 105;
	CHECK(best(7, 20, as_is) == EagleStrike);
	known[DragonPunch] = 130;
	CHECK(best(7, 25, as_is) == DragonPunch);
	known[FlyingKick] = 1;
	CHECK(best(7, 30, as_is) == FlyingKick);
	known.clear();
	CHECK(best(7, 60, as_is) == 0);

	// A warrior: with a shield it bashes. Without, it kicks, or slams when it's big, for the stun; from 55 a kick stuns too.
	known = {{Kick, 149}, {Bash, 180}};
	CHECK(best(1, 40, shield) == Bash && best(1, 60, shield) == Bash);
	CHECK(best(1, 40, as_is) == Kick && best(1, 40, big) == Bash);
	known[Kick] = known[Bash] = 200;
	CHECK(best(1, 60, big) == Kick);
	known = {{Bash, 180}};
	CHECK(best(3, 40, as_is) == 0 && best(3, 40, shield) == Bash); // a paladin has no kick
	known = {{Kick, 100}};
	CHECK(best(4, 40, shield) == Kick);
	known.clear();
	CHECK(best(10, 40, big) == Bash && best(10, 40, shield) == 0); // a shaman: its race's, or none

	// A rogue needs something to stab with.
	known = {{Backstab, 100}};
	CHECK(best(9, 20, as_is) == 0);
	CHECK(best(9, 20, [](Striker &who) { who.pierces = true, who.weapon_damage = 6, who.big = true; }) == Backstab);
}

TEST(SightIsRoundTheCorner)
{
	Sighting sight;
	CHECK(sight.Look(1, true, 1000) && sight.LostFor(1000) == 0); // in sight from the start
	CHECK(!sight.Look(1, false, 1100) && sight.LostFor(1600) == 500);
	CHECK(!sight.Look(1, true, 2000)); // only its edge
	CHECK(!sight.Look(1, false, 2100) && !sight.Look(1, true, 2200) && !sight.Look(1, true, 2400));
	CHECK(sight.Look(1, true, 2500) && sight.LostFor(2500) == 0);
	CHECK(!sight.Look(1, false, 2600) && sight.Look(2, true, 2700)); // somebody else
}

// The server's own Maps folder, when MYCLIENT_MAPS names it: every zone's files.
TEST(RealZonesHaveRoutes)
{
	const char *dir = std::getenv("MYCLIENT_MAPS");
	if (!dir)
		return;
	int zones = 0;
	for (uint32_t id = 1; id < 300; ++id) {
		const std::string name = ShortZoneName(id);
		std::error_code ec;
		if (name.empty() || !std::filesystem::exists(std::filesystem::path(dir) / (name + ".map"), ec))
			continue;
		std::string error;
		auto routes = ZoneRoutes::Load(dir, name, error);
		CHECK(routes != nullptr);
		if (!routes)
			printf("  %s: %s\n", name.c_str(), error.c_str());
		++zones;
	}
	CHECK(zones > 170);
	// Lower Guk, from the live side's stairs round to a room next to them: a .path; and a mesh, over hills.
	std::string error;
	for (const char *zone : {"gukbottom", "qeynos"}) {
		auto routes = ZoneRoutes::Load(dir, zone, error);
		const bool guk = std::string(zone) == "gukbottom";
		const Place from = guk ? Place{686, 1116, -108} : Place{-50, 200, 3}, to = guk ? Place{-216, 1198, -80} : Place{200, 100, 3};
		CHECK(routes && routes->Find(from, to, 3.75f).kind != RoutePlan::Kind::None);
	}
}

int main()
{
	std::srand(static_cast<unsigned>(std::time(nullptr)));
	for (const Test &test : Tests()) {
		int before = g_failures;
		printf("%s\n", test.name);
		test.run();
		if (g_failures != before)
			printf("  -> %d failed\n", g_failures - before);
	}
	std::error_code ec;
	std::filesystem::remove_all(TempDir(), ec);
	printf("%d checks, %d failed, %zu tests\n", g_checks, g_failures, Tests().size());
	return g_failures == 0 ? 0 : 1;
}
