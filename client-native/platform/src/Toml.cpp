// SPDX-License-Identifier: MIT
// Platform::TomlFile (see Toml.h). Standard C++ only.
#include "../include/Toml.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace Platform
{
	namespace
	{
		std::string Trim(const std::string& s)
		{
			const auto b = s.find_first_not_of(" \t\r\n");
			if (b == std::string::npos)
				return {};
			const auto e = s.find_last_not_of(" \t\r\n");
			return s.substr(b, e - b + 1);
		}

		bool IsBareKey(const std::string& k)
		{
			if (k.empty())
				return false;
			for (char c : k)
				if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
					return false;
			return true;
		}

		// value text up to a comment; strings are kept whole (with their quotes)
		bool CutValue(const std::string& rest, std::string& raw)
		{
			const std::string t = Trim(rest);
			if (t.empty())
				return false;
			if (t[0] == '"')
			{
				size_t i = 1;
				for (; i < t.size(); ++i)
				{
					if (t[i] == '\\') { ++i; continue; }
					if (t[i] == '"') break;
				}
				if (i >= t.size())
					return false;
				const std::string after = Trim(t.substr(i + 1));
				if (!after.empty() && after[0] != '#')
					return false;
				raw = t.substr(0, i + 1);
				return true;
			}
			if (t[0] == '[')	// one-line array of plain values or strings
			{
				bool inStr = false;
				for (size_t i = 1; i < t.size(); ++i)
				{
					if (inStr && t[i] == '\\') { ++i; continue; }
					if (t[i] == '"') inStr = !inStr;
					else if (!inStr && t[i] == ']')
					{
						const std::string after = Trim(t.substr(i + 1));
						if (!after.empty() && after[0] != '#')
							return false;
						raw = t.substr(0, i + 1);
						return true;
					}
				}
				return false;
			}
			const auto hash = t.find('#');
			raw = Trim(hash == std::string::npos ? t : t.substr(0, hash));
			if (raw == "true" || raw == "false")
				return true;
			char* end = nullptr;
			const std::string num = raw;	// TOML allows '_' between digits
			std::string plain;
			for (char c : num)
				if (c != '_')
					plain += c;
			errno = 0;
			std::strtod(plain.c_str(), &end);
			return !plain.empty() && end && *end == '\0' && errno == 0;
		}

		bool Unquote(const std::string& raw, std::string& out)
		{
			if (raw.size() < 2 || raw.front() != '"' || raw.back() != '"')
				return false;
			out.clear();
			for (size_t i = 1; i + 1 < raw.size(); ++i)
			{
				char c = raw[i];
				if (c != '\\')
				{
					out += c;
					continue;
				}
				if (++i >= raw.size() - 1)	// the closing quote is at size() - 1
					return false;
				switch (raw[i])
				{
					case '"': out += '"'; break;
					case '\\': out += '\\'; break;
					case 'n': out += '\n'; break;
					case 't': out += '\t'; break;
					case 'r': out += '\r'; break;
					case 'u':
					{
						if (i + 4 >= raw.size() - 1)	// four hex digits before the closing quote
							return false;
						const unsigned long cp = std::strtoul(raw.substr(i + 1, 4).c_str(), nullptr, 16);
						i += 4;
						if (cp < 0x80) out += char(cp);
						else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
						else { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
						break;
					}
					default: return false;
				}
			}
			return true;
		}
	}

	std::string TomlFile::Quote(const std::string& value)
	{
		std::string s = "\"";
		for (unsigned char c : value)
		{
			switch (c)
			{
				case '"': s += "\\\""; break;
				case '\\': s += "\\\\"; break;
				case '\n': s += "\\n"; break;
				case '\t': s += "\\t"; break;
				case '\r': s += "\\r"; break;
				default:
					if (c < 0x20)
					{
						char buf[8];
						std::snprintf(buf, sizeof(buf), "\\u%04x", c);
						s += buf;
					}
					else
						s += char(c);
			}
		}
		return s + "\"";
	}

	TomlFile::LoadResult TomlFile::Load(const std::string& path, std::string* error)
	{
		m_entries.clear();
		std::ifstream in(path, std::ios::binary);
		if (!in)
			return LoadResult::Missing;
		std::string line, table;
		int lineNo = 0;
		while (std::getline(in, line))
		{
			++lineNo;
			if (lineNo == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0)
				line.erase(0, 3);
			const std::string t = Trim(line);
			if (t.empty() || t[0] == '#')
				continue;
			if (t[0] == '[')
			{
				const auto close = t.find(']');
				const std::string name = close == std::string::npos ? std::string() : Trim(t.substr(1, close - 1));
				const std::string after = close == std::string::npos ? std::string() : Trim(t.substr(close + 1));
				if (!IsBareKey(name) || (!after.empty() && after[0] != '#'))
				{
					if (error) *error = "line " + std::to_string(lineNo) + ": bad table";
					m_entries.clear();
					return LoadResult::Broken;
				}
				table = name;
				continue;
			}
			const auto eq = t.find('=');
			std::string raw;
			if (eq == std::string::npos || !IsBareKey(Trim(t.substr(0, eq))) || !CutValue(t.substr(eq + 1), raw))
			{
				if (error) *error = "line " + std::to_string(lineNo) + ": bad key or value";
				m_entries.clear();
				return LoadResult::Broken;
			}
			SetRaw(table, Trim(t.substr(0, eq)), raw);
		}
		return LoadResult::Ok;
	}

	bool TomlFile::Save(const std::string& path) const
	{
		std::ostringstream out;
		std::string table;
		bool first = true;
		// top-level keys first, then each table once, in file order
		for (const auto& e : m_entries)
			if (e.table.empty())
				out << e.key << " = " << e.raw << "\n";
		std::vector<std::string> tables;
		for (const auto& e : m_entries)
		{
			if (e.table.empty())
				continue;
			bool seen = false;
			for (const auto& t : tables)
				seen = seen || t == e.table;
			if (!seen)
				tables.push_back(e.table);
		}
		for (const auto& t : tables)
		{
			out << (first && out.tellp() == 0 ? "" : "\n") << "[" << t << "]\n";
			first = false;
			for (const auto& e : m_entries)
				if (e.table == t)
					out << e.key << " = " << e.raw << "\n";
		}

		const std::string tmp = path + ".tmp";
		{
			std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
			if (!f)
				return false;
			const std::string s = out.str();
			f.write(s.data(), static_cast<std::streamsize>(s.size()));
			f.flush();
			if (!f)
				return false;
		}
#if defined(_WIN32)
		CopyFileA(path.c_str(), (path + ".bak").c_str(), FALSE);	// fails harmlessly on the first save
		return MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
		chmod(tmp.c_str(), 0600);	// settings and the account name: for the user only
		{
			std::ifstream src(path, std::ios::binary);
			if (src)
			{
				std::ofstream bak(path + ".bak", std::ios::binary | std::ios::trunc);
				bak << src.rdbuf();
				chmod((path + ".bak").c_str(), 0600);
			}
		}
		return std::rename(tmp.c_str(), path.c_str()) == 0;
#endif
	}

	const std::string* TomlFile::FindRaw(const std::string& table, const std::string& key) const
	{
		for (const auto& e : m_entries)
			if (e.table == table && e.key == key)
				return &e.raw;
		return nullptr;
	}

	bool TomlFile::GetString(const std::string& table, const std::string& key, std::string& out) const
	{
		const std::string* raw = FindRaw(table, key);
		return raw && Unquote(*raw, out);
	}

	bool TomlFile::GetInt(const std::string& table, const std::string& key, long long& out) const
	{
		const std::string* raw = FindRaw(table, key);
		if (!raw || raw->empty() || (*raw)[0] == '"')
			return false;
		std::string plain;
		for (char c : *raw)
			if (c != '_')
				plain += c;
		char* end = nullptr;
		const long long v = std::strtoll(plain.c_str(), &end, 10);
		if (!end || *end != '\0')
			return false;
		out = v;
		return true;
	}

	bool TomlFile::GetDouble(const std::string& table, const std::string& key, double& out) const
	{
		const std::string* raw = FindRaw(table, key);
		if (!raw || raw->empty() || (*raw)[0] == '"' || *raw == "true" || *raw == "false")
			return false;
		std::string plain;
		for (char c : *raw)
			if (c != '_')
				plain += c;
		char* end = nullptr;
		const double v = std::strtod(plain.c_str(), &end);
		if (!end || *end != '\0')
			return false;
		out = v;
		return true;
	}

	bool TomlFile::GetBool(const std::string& table, const std::string& key, bool& out) const
	{
		const std::string* raw = FindRaw(table, key);
		if (!raw || (*raw != "true" && *raw != "false"))
			return false;
		out = *raw == "true";
		return true;
	}

	void TomlFile::SetRaw(const std::string& table, const std::string& key, const std::string& raw)
	{
		for (auto& e : m_entries)
			if (e.table == table && e.key == key)
			{
				e.raw = raw;
				return;
			}
		m_entries.push_back({ table, key, raw });
	}

	void TomlFile::SetString(const std::string& table, const std::string& key, const std::string& value) { SetRaw(table, key, Quote(value)); }
	void TomlFile::SetInt(const std::string& table, const std::string& key, long long value) { SetRaw(table, key, std::to_string(value)); }
	void TomlFile::SetBool(const std::string& table, const std::string& key, bool value) { SetRaw(table, key, value ? "true" : "false"); }

	void TomlFile::SetDouble(const std::string& table, const std::string& key, double value)
	{
		char buf[32];
		std::snprintf(buf, sizeof(buf), "%.3f", value);
		SetRaw(table, key, buf);
	}
}
