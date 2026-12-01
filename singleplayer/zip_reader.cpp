#include "zip_reader.h"

#include "inflate.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <system_error>

namespace
{
	namespace fs = std::filesystem;

	uint16_t U16(const uint8_t *p)
	{
		return static_cast<uint16_t>(p[0] | (p[1] << 8));
	}

	uint32_t U32(const uint8_t *p)
	{
		return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
	}

	uint64_t U64(const uint8_t *p)
	{
		return uint64_t(U32(p)) | (uint64_t(U32(p + 4)) << 32);
	}

	const std::array<uint32_t, 256> &CrcTable()
	{
		static const std::array<uint32_t, 256> table = [] {
			std::array<uint32_t, 256> t{};
			for (uint32_t i = 0; i < 256; ++i) {
				uint32_t c = i;
				for (int k = 0; k < 8; ++k)
					c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
				t[i] = c;
			}
			return t;
		}();
		return table;
	}
}

uint32_t sp::Crc32(const uint8_t *data, size_t size, uint32_t crc)
{
	const auto &table = CrcTable();
	crc = ~crc;
	for (size_t i = 0; i < size; ++i)
		crc = table[(crc ^ data[i]) & 0xff] ^ (crc >> 8);
	return ~crc;
}

bool sp::ZipReader::ReadAt(uint64_t offset, void *data, size_t size)
{
	if (offset > m_file_size || size > m_file_size - offset)
		return false;
	m_file.clear();
	m_file.seekg(static_cast<std::streamoff>(offset));
	m_file.read(static_cast<char *>(data), static_cast<std::streamsize>(size));
	return static_cast<size_t>(m_file.gcount()) == size;
}

bool sp::ZipReader::Open(const std::string &path, std::string &error)
{
	m_entries.clear();
	fs::path file_path = fs::u8path(path);
	m_file.open(file_path, std::ios::binary);
	std::error_code ec;
	m_file_size = fs::file_size(file_path, ec);
	if (!m_file || ec) {
		error = "can't read " + path;
		return false;
	}

	// The end of central directory record, in the last 64 KB (its comment's at most 65535 bytes).
	size_t tail = static_cast<size_t>(std::min<uint64_t>(m_file_size, 22 + 65535 + 20));
	std::vector<uint8_t> end(tail);
	if (tail < 22 || !ReadAt(m_file_size - tail, end.data(), tail)) {
		error = path + " isn't a zip";
		return false;
	}
	size_t eocd = std::string::npos;
	for (size_t i = tail - 22 + 1; i-- > 0;)
		if (U32(&end[i]) == 0x06054b50) {
			eocd = i;
			break;
		}
	if (eocd == std::string::npos) {
		error = path + " isn't a zip (no central directory)";
		return false;
	}
	uint64_t count = U16(&end[eocd + 10]);
	uint64_t cd_size = U32(&end[eocd + 12]);
	uint64_t cd_offset = U32(&end[eocd + 16]);
	if (count == 0xffff || cd_size == 0xffffffff || cd_offset == 0xffffffff) {
		// zip64: its locator is right before the record, and points at the zip64 record.
		if (eocd < 20 || U32(&end[eocd - 20]) != 0x07064b50) {
			error = path + ": zip64 locator missing";
			return false;
		}
		uint64_t record_at = U64(&end[eocd - 20 + 8]);
		uint8_t record[56];
		if (!ReadAt(record_at, record, sizeof(record)) || U32(record) != 0x06064b50) {
			error = path + ": bad zip64 record";
			return false;
		}
		count = U64(record + 32);
		cd_size = U64(record + 40);
		cd_offset = U64(record + 48);
	}

	std::vector<uint8_t> cd;
	if (cd_size > (1u << 30)) {
		error = path + ": central directory too big";
		return false;
	}
	cd.resize(static_cast<size_t>(cd_size));
	if (!ReadAt(cd_offset, cd.data(), cd.size())) {
		error = path + ": can't read the central directory";
		return false;
	}
	size_t pos = 0;
	for (uint64_t i = 0; i < count; ++i) {
		if (pos + 46 > cd.size() || U32(&cd[pos]) != 0x02014b50) {
			error = path + ": bad central directory entry";
			return false;
		}
		const uint8_t *h = &cd[pos];
		Entry entry;
		entry.made_by = U16(h + 4);
		entry.external = U32(h + 38);
		entry.flags = U16(h + 8);
		entry.method = U16(h + 10);
		entry.crc = U32(h + 16);
		entry.compressed = U32(h + 20);
		entry.size = U32(h + 24);
		uint16_t name_len = U16(h + 28), extra_len = U16(h + 30), comment_len = U16(h + 32);
		entry.header = U32(h + 42);
		if (pos + 46 + name_len + extra_len + comment_len > cd.size()) {
			error = path + ": bad central directory entry";
			return false;
		}
		entry.name.assign(reinterpret_cast<const char *>(h + 46), name_len);
		std::replace(entry.name.begin(), entry.name.end(), '\\', '/');
		// zip64 extra field: the 64-bit values, for the fields that are 0xffffffff, in this order.
		const uint8_t *extra = h + 46 + name_len;
		for (size_t e = 0; e + 4 <= extra_len;) {
			uint16_t id = U16(extra + e), len = U16(extra + e + 2);
			if (e + 4 + len > extra_len)
				break;
			if (id == 0x0001) {
				const uint8_t *v = extra + e + 4;
				size_t left = len;
				auto take = [&](uint64_t &field) {
					if (field == 0xffffffff && left >= 8) {
						field = U64(v);
						v += 8;
						left -= 8;
					}
				};
				take(entry.size);
				take(entry.compressed);
				take(entry.header);
			}
			e += 4 + len;
		}
		m_entries.push_back(std::move(entry));
		pos += 46 + name_len + extra_len + comment_len;
	}
	return true;
}

uint64_t sp::ZipReader::TotalSize() const
{
	uint64_t total = 0;
	for (const auto &entry : m_entries)
		total += entry.size;
	return total;
}

bool sp::ZipReader::Read(const Entry &entry, std::vector<uint8_t> &out, std::string &error)
{
	out.clear();
	if (entry.flags & 1) {
		error = entry.name + " is encrypted";
		return false;
	}
	uint8_t local[30];
	if (!ReadAt(entry.header, local, sizeof(local)) || U32(local) != 0x04034b50) {
		error = entry.name + ": bad local header";
		return false;
	}
	uint64_t data_at = entry.header + 30 + U16(local + 26) + U16(local + 28);
	if (entry.compressed > (1ull << 32)) {
		error = entry.name + " is too big";
		return false;
	}
	std::vector<uint8_t> data(static_cast<size_t>(entry.compressed));
	if (!ReadAt(data_at, data.data(), data.size())) {
		error = entry.name + ": truncated";
		return false;
	}
	if (entry.method == 0)
		out = std::move(data);
	else if (entry.method == 8) {
		out.reserve(static_cast<size_t>(entry.size));
		if (!Inflate::Raw(data.data(), data.size(), out)) {
			error = entry.name + ": corrupt data";
			return false;
		}
	}
	else {
		error = entry.name + ": compression method " + std::to_string(entry.method) + " isn't supported";
		return false;
	}
	if (out.size() != entry.size || Crc32(out.data(), out.size()) != entry.crc) {
		error = entry.name + ": CRC or size mismatch";
		return false;
	}
	return true;
}

std::string sp::ZipReader::SafePath(const std::string &name)
{
	if (name.empty() || name[0] == '/' || name.find(':') != std::string::npos)
		return "";
	std::string out;
	size_t start = 0;
	while (start <= name.size()) {
		size_t slash = name.find('/', start);
		std::string part = name.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
		if (part == "..")
			return "";
		if (!part.empty() && part != ".") {
			if (!out.empty())
				out += '/';
			out += part;
		}
		if (slash == std::string::npos)
			break;
		start = slash + 1;
	}
	return out;
}

bool sp::ZipReader::ExtractAll(const std::string &dir, const std::function<bool(uint64_t, uint64_t)> &progress, std::string &error)
{
	fs::path root = fs::u8path(dir);
	std::error_code ec;
	fs::create_directories(root, ec);
	uint64_t total = TotalSize(), done = 0;
	std::vector<uint8_t> data;
	for (const auto &entry : m_entries) {
		std::string relative = SafePath(entry.name);
		if (relative.empty()) {
			if (entry.Directory() && (entry.name == "/" || entry.name == "./"))
				continue;
			error = "unsafe path in the zip: " + entry.name;
			return false;
		}
		fs::path target = root / fs::u8path(relative);
		if (entry.Directory()) {
			fs::create_directories(target, ec);
			continue;
		}
		fs::create_directories(target.parent_path(), ec);
		if (!Read(entry, data, error))
			return false;
		std::ofstream out(target, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
		if (!out) {
			error = "can't write " + target.u8string();
			return false;
		}
		out.close();
		// A Unix zip's executables stay executable (the Linux test bundles' programs); Windows has
		// no such bit.
		if ((entry.made_by >> 8) == 3 && ((entry.external >> 16) & 0111))
			fs::permissions(target, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
				fs::perm_options::add, ec);
		done += entry.size;
		if (progress && !progress(done, total)) {
			error = "cancelled";
			return false;
		}
	}
	return true;
}
