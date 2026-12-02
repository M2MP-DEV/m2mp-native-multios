// SPDX-License-Identifier: MIT
// Platform::Settings: key=value text file (UTF-8), the same on every system.
// Lines starting with '#' or ';' are comments; keys are case-sensitive.
#include "../include/Platform.h"

#include <fstream>
#include <string>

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
	}

	bool Settings::Load(const std::string& path)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in)
			return false;
		std::string line;
		while (std::getline(in, line))
		{
			const std::string t = Trim(line);
			if (t.empty() || t[0] == '#' || t[0] == ';')
				continue;
			const auto eq = t.find('=');
			if (eq == std::string::npos)
				continue;
			m_values[Trim(t.substr(0, eq))] = Trim(t.substr(eq + 1));
		}
		return true;
	}

	bool Settings::Save(const std::string& path) const
	{
		const std::string tmp = path + ".tmp";
		{
			std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
			if (!out)
				return false;
			for (const auto& [k, v] : m_values)
				out << k << '=' << v << '\n';
			if (!out)
				return false;
		}
		std::remove(path.c_str());
		return std::rename(tmp.c_str(), path.c_str()) == 0;
	}

	std::string Settings::Get(const std::string& key, const std::string& def) const
	{
		const auto it = m_values.find(key);
		return it == m_values.end() ? def : it->second;
	}

	int Settings::GetInt(const std::string& key, int def) const
	{
		const auto it = m_values.find(key);
		if (it == m_values.end())
			return def;
		try { return std::stoi(it->second); }
		catch (...) { return def; }
	}

	void Settings::Set(const std::string& key, const std::string& value) { m_values[key] = value; }
	void Settings::SetInt(const std::string& key, int value) { m_values[key] = std::to_string(value); }
}
