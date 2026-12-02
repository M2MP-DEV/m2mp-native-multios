// SPDX-License-Identifier: MIT
// M2Tree.h - converted SpeedTree trees (.m2tree), shared by the converter
// (tools/m2tree_convert, Windows, uses the original SpeedTreeRT) and the
// replacement runtime (SpeedTreeRTLite.cpp, all platforms).
//
// SpeedTreeRT generates the tree geometry from the .spt parameters inside a
// closed library. The client only ever draws the highest level of detail
// with static lighting and no wind, so the converter stores exactly what
// SpeedTreeRT hands out for that state: branch and frond vertices with all
// strip LODs, the leaf clusters of every leaf LOD, textures, materials,
// bounding box and collision objects. The only camera-dependent part, the
// leaf quads that turn towards the camera, is stored for a reference camera
// and rotated at run time (M2TreeRotateLeaves); the converter checks that
// rotation against SpeedTreeRT for several cameras.
//
// Format (little endian): "M2TR", u32 version, then the fields in the
// order of Write() below. Readers check every length against the buffer.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace m2tree
{
	constexpr uint32_t kMagic = 0x5254324Du;   // "M2TR"
	constexpr uint32_t kVersion = 1;

	struct Indexed
	{
		uint16_t vertexCount = 0;
		std::vector<uint32_t> colors;                       // as SpeedTreeRT returns them (ABGR)
		std::vector<float> coords, normals, tex0, tex1;     // 3, 3, 2, 2 per vertex
		std::vector<std::vector<std::vector<uint16_t>>> lods;  // lod -> strips -> indices
		float alphaTest = 0;
	};

	struct LeafLod
	{
		bool active = false;
		float alphaTest = 0;
		std::vector<uint8_t> mapIndices, clusterIndices;
		std::vector<float> centers, normals;   // 3 per leaf
		std::vector<uint32_t> colors;
		std::vector<float> texCoords;          // 8 per leaf (4 corners s,t)
		std::vector<float> corners;            // 16 per leaf (4 corners x,y,z,0), reference camera
	};

	struct Collision
	{
		uint32_t type = 0;
		float position[3]{}, dimensions[3]{};
	};

	struct Tree
	{
		float boundingBox[6]{};
		float materials[3][13]{};              // branch, frond, leaf
		float leafLightingAdjustment = 0;
		float size = 0, sizeVariance = 0;
		bool hasComposite = false, hasSelfShadow = false;
		std::string branchTexture, compositeTexture, selfShadowTexture;
		std::vector<std::string> leafTextures, frondTextures;
		std::vector<Collision> collisions;
		Indexed branches, fronds;
		std::vector<LeafLod> leaves;
	};

	// Leaf quads face the camera. SpeedTreeRT turns each leaf cluster by the
	// camera azimuth (around +Z, the up axis) and pitch (around Y) inside the
	// cluster's own frame Rz(alpha), alpha being the azimuth of the cluster
	// quad's normal for the reference camera (1,0,0), where the corners are
	// stored: m = Rz(alpha) * Rz(az) * Ry(-asin(dir.z)) * Rz(-alpha).
	// Measured against SpeedTreeRT 1.6 by the converter (exact to 1e-3).
	inline float LeafAlpha(const float* ref16)
	{
		const float u[3] = { ref16[4] - ref16[0], ref16[5] - ref16[1], ref16[6] - ref16[2] };
		const float v[3] = { ref16[12] - ref16[0], ref16[13] - ref16[1], ref16[14] - ref16[2] };
		return std::atan2(u[2] * v[0] - u[0] * v[2], u[1] * v[2] - u[2] * v[1]);   // atan2(n.y, n.x)
	}

	struct CameraAngles { float ca = 1, sa = 0, cp = 1, sp = 0; };

	inline CameraAngles CameraFromDirection(const float* dir)
	{
		const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
		CameraAngles c;
		if (len <= 1e-6f) return c;
		const float dz = std::fmax(-1.0f, std::fmin(1.0f, dir[2] / len));
		const float az = std::atan2(dir[1], dir[0]), pitch = -std::asin(dz);
		c.ca = std::cos(az); c.sa = std::sin(az); c.cp = std::cos(pitch); c.sp = std::sin(pitch);
		return c;
	}

	inline void LeafRotation(const CameraAngles& c, float alpha, float* m9)
	{
		const float cq = std::cos(alpha), sq = std::sin(alpha);
		// Rz(alpha + az) * Ry(pitch) * Rz(-alpha)
		const float ca = cq * c.ca - sq * c.sa, sa = sq * c.ca + cq * c.sa;
		const float a[9] = { ca * c.cp, -sa, ca * c.sp, sa * c.cp, ca, sa * c.sp, -c.sp, 0, c.cp };
		const float r[9] = { cq, sq, 0, -sq, cq, 0, 0, 0, 1 };
		for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j)
			m9[i * 3 + j] = a[i * 3] * r[j] + a[i * 3 + 1] * r[3 + j] + a[i * 3 + 2] * r[6 + j];
	}

	inline void RotateCorners(const float* m9, const float* in16, float* out16)
	{
		for (int c = 0; c < 4; ++c)
		{
			const float* v = in16 + c * 4;
			float* o = out16 + c * 4;
			o[0] = m9[0] * v[0] + m9[1] * v[1] + m9[2] * v[2];
			o[1] = m9[3] * v[0] + m9[4] * v[1] + m9[5] * v[2];
			o[2] = m9[6] * v[0] + m9[7] * v[1] + m9[8] * v[2];
			o[3] = 0;
		}
	}

	// ------------------------------------------------------------ writer
	class Writer
	{
	public:
		std::vector<uint8_t> out;
		template <class T> void Pod(const T& v) { const auto* p = reinterpret_cast<const uint8_t*>(&v); out.insert(out.end(), p, p + sizeof(T)); }
		template <class T> void Vec(const std::vector<T>& v) { Pod(uint32_t(v.size())); if (!v.empty()) { const auto* p = reinterpret_cast<const uint8_t*>(v.data()); out.insert(out.end(), p, p + v.size() * sizeof(T)); } }
		void Str(const std::string& s) { Pod(uint32_t(s.size())); out.insert(out.end(), s.begin(), s.end()); }
	};

	inline void WriteIndexed(Writer& w, const Indexed& x)
	{
		w.Pod(x.vertexCount); w.Vec(x.colors); w.Vec(x.coords); w.Vec(x.normals); w.Vec(x.tex0); w.Vec(x.tex1);
		w.Pod(uint32_t(x.lods.size()));
		for (const auto& lod : x.lods) { w.Pod(uint32_t(lod.size())); for (const auto& s : lod) w.Vec(s); }
		w.Pod(x.alphaTest);
	}

	inline std::vector<uint8_t> Write(const Tree& t)
	{
		Writer w;
		w.Pod(kMagic); w.Pod(kVersion);
		w.Pod(t.boundingBox); w.Pod(t.materials); w.Pod(t.leafLightingAdjustment); w.Pod(t.size); w.Pod(t.sizeVariance);
		w.Pod(uint8_t(t.hasComposite)); w.Pod(uint8_t(t.hasSelfShadow));
		w.Str(t.branchTexture); w.Str(t.compositeTexture); w.Str(t.selfShadowTexture);
		w.Pod(uint32_t(t.leafTextures.size())); for (const auto& s : t.leafTextures) w.Str(s);
		w.Pod(uint32_t(t.frondTextures.size())); for (const auto& s : t.frondTextures) w.Str(s);
		w.Pod(uint32_t(t.collisions.size())); for (const auto& c : t.collisions) w.Pod(c);
		WriteIndexed(w, t.branches); WriteIndexed(w, t.fronds);
		w.Pod(uint32_t(t.leaves.size()));
		for (const auto& l : t.leaves)
		{
			w.Pod(uint8_t(l.active)); w.Pod(l.alphaTest);
			w.Vec(l.mapIndices); w.Vec(l.clusterIndices); w.Vec(l.centers); w.Vec(l.normals); w.Vec(l.colors); w.Vec(l.texCoords); w.Vec(l.corners);
		}
		return std::move(w.out);
	}

	// ------------------------------------------------------------ reader
	class Reader
	{
	public:
		Reader(const uint8_t* p, size_t n) : m_p(p), m_end(p + n) {}
		bool ok = true;
		template <class T> void Pod(T& v) { if (!Take(sizeof(T))) { std::memset(&v, 0, sizeof(T)); return; } std::memcpy(&v, m_p - sizeof(T), sizeof(T)); }
		template <class T> void Vec(std::vector<T>& v, size_t maxCount = 1u << 22)
		{
			uint32_t n = 0; Pod(n);
			if (!ok || n > maxCount || size_t(m_end - m_p) / sizeof(T) < n) { ok = false; v.clear(); return; }
			v.resize(n); if (n) std::memcpy(v.data(), m_p, n * sizeof(T)); m_p += n * sizeof(T);
		}
		void Str(std::string& s)
		{
			uint32_t n = 0; Pod(n);
			if (!ok || n > 4096 || size_t(m_end - m_p) < n) { ok = false; s.clear(); return; }
			s.assign(reinterpret_cast<const char*>(m_p), n); m_p += n;
		}
		uint32_t Count(uint32_t max) { uint32_t n = 0; Pod(n); if (n > max) ok = false; return ok ? n : 0; }
	private:
		bool Take(size_t n) { if (!ok || size_t(m_end - m_p) < n) { ok = false; return false; } m_p += n; return true; }
		const uint8_t* m_p;
		const uint8_t* m_end;
	};

	inline bool ReadIndexed(Reader& r, Indexed& x)
	{
		r.Pod(x.vertexCount); r.Vec(x.colors); r.Vec(x.coords); r.Vec(x.normals); r.Vec(x.tex0); r.Vec(x.tex1);
		const uint32_t lods = r.Count(16);
		x.lods.resize(lods);
		for (auto& lod : x.lods) { lod.resize(r.Count(4096)); for (auto& s : lod) r.Vec(s); }
		r.Pod(x.alphaTest);
		const size_t n = x.vertexCount;
		if (x.colors.size() != n || x.coords.size() != n * 3 || x.normals.size() != n * 3 || x.tex0.size() != n * 2 || x.tex1.size() != n * 2) return false;
		for (const auto& lod : x.lods) for (const auto& s : lod) { if (s.size() > 0xFFFF) return false; for (uint16_t i : s) if (i >= n) return false; }
		return r.ok;
	}

	inline bool Read(const uint8_t* data, size_t size, Tree& t)
	{
		Reader r(data, size);
		uint32_t magic = 0, version = 0; r.Pod(magic); r.Pod(version);
		if (magic != kMagic || version != kVersion) return false;
		r.Pod(t.boundingBox); r.Pod(t.materials); r.Pod(t.leafLightingAdjustment); r.Pod(t.size); r.Pod(t.sizeVariance);
		uint8_t b = 0; r.Pod(b); t.hasComposite = b != 0; r.Pod(b); t.hasSelfShadow = b != 0;
		r.Str(t.branchTexture); r.Str(t.compositeTexture); r.Str(t.selfShadowTexture);
		t.leafTextures.resize(r.Count(256)); for (auto& s : t.leafTextures) r.Str(s);
		t.frondTextures.resize(r.Count(256)); for (auto& s : t.frondTextures) r.Str(s);
		t.collisions.resize(r.Count(1024)); for (auto& c : t.collisions) { r.Pod(c); if (c.type > 2) return false; }
		if (!r.ok || !ReadIndexed(r, t.branches) || !ReadIndexed(r, t.fronds)) return false;
		t.leaves.resize(r.Count(16));
		for (auto& l : t.leaves)
		{
			r.Pod(b); l.active = b != 0; r.Pod(l.alphaTest);
			r.Vec(l.mapIndices); r.Vec(l.clusterIndices); r.Vec(l.centers); r.Vec(l.normals); r.Vec(l.colors); r.Vec(l.texCoords); r.Vec(l.corners);
			const size_t n = l.mapIndices.size();
			if (n > 0xFFFF || l.clusterIndices.size() != n || l.centers.size() != n * 3 || l.normals.size() != n * 3 || l.colors.size() != n
				|| l.texCoords.size() != n * 8 || l.corners.size() != n * 16) return false;
		}
		return r.ok;
	}
}
