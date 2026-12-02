// SPDX-License-Identifier: MIT
// m2tree_convert - SpeedTree .spt -> .m2tree (Windows x64, original SpeedTreeRT)
//
//   m2tree_convert <in-folder> <out-folder>
//
// Converts every *.spt below <in-folder> (an m2pack extraction) into
// <out-folder>/<same relative path>.m2tree with exactly the state the client
// asks SpeedTreeRT for (CSpeedTreeWrapper::LoadTree): texture flip, static
// lighting, no wind, one rocking group, Compute(nullptr, seed 1), LOD 1.0.
// The leaf quads are stored for the camera direction (1,0,0); every tree is
// checked against SpeedTreeRT for further camera directions with the rotation
// the runtime uses (m2tree::LeafRotation). Exit code 1 if any tree fails.
#include <SpeedTreeRT.h>
#include "M2Tree.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace
{
	std::string S(const char* p) { return p ? p : ""; }
	void Stage(const char* s) { if (std::getenv("M2TREE_VERBOSE")) { std::fprintf(stderr, "  %s\n", s); std::fflush(stderr); } }

	void TakeIndexed(CSpeedTreeRT& rt, CSpeedTreeRT::SGeometry& g, bool fronds, m2tree::Indexed& x)
	{
		const unsigned long bit = fronds ? SpeedTree_FrondGeometry : SpeedTree_BranchGeometry;
		rt.GetGeometry(g, bit);
		const auto& s = fronds ? g.m_sFronds : g.m_sBranches;
		x.alphaTest = fronds ? g.m_fFrondAlphaTestValue : g.m_fBranchAlphaTestValue;
		x.vertexCount = s.m_usVertexCount;
		const size_t n = s.m_usVertexCount;
		auto copy = [&](const float* p, size_t k, std::vector<float>& v) { v.assign(n * k, 0.0f); if (p) std::memcpy(v.data(), p, n * k * sizeof(float)); };
		x.colors.assign(n, 0xFFFFFFFFu);
		if (s.m_pColors) for (size_t i = 0; i < n; ++i) x.colors[i] = uint32_t(s.m_pColors[i]);
		copy(s.m_pCoords, 3, x.coords); copy(s.m_pNormals, 3, x.normals); copy(s.m_pTexCoords0, 2, x.tex0); copy(s.m_pTexCoords1, 2, x.tex1);
		const unsigned short lods = fronds ? rt.GetNumFrondLodLevels() : rt.GetNumBranchLodLevels();
		x.lods.assign(lods, {});
		for (unsigned short l = 0; l < lods; ++l)
		{
			if (fronds) rt.GetGeometry(g, bit, -1, short(l)); else rt.GetGeometry(g, bit, short(l));
			for (unsigned short k = 0; s.m_pStrips && s.m_pStripLengths && k < s.m_usNumStrips; ++k)
				x.lods[l].emplace_back(s.m_pStrips[k], s.m_pStrips[k] + s.m_pStripLengths[k]);
		}
	}

	const float kRefDir[3] = { 1, 0, 0 };

	void TakeLeaves(CSpeedTreeRT& rt, CSpeedTreeRT::SGeometry& g, m2tree::Tree& t)
	{
		const float pos[3] = { 0, 0, 0 };
		CSpeedTreeRT::SetCamera(pos, kRefDir);
		const unsigned short lods = rt.GetNumLeafLodLevels();
		t.leaves.assign(lods, {});
		for (unsigned short l = 0; l < lods; ++l)
		{
			rt.GetGeometry(g, SpeedTree_LeafGeometry, -1, -1, short(l));
			const auto& s = g.m_sLeaves0;
			auto& o = t.leaves[l];
			o.active = s.m_bIsActive; o.alphaTest = s.m_fAlphaTestValue;
			const size_t n = (s.m_pLeafMapIndices && s.m_pCenterCoords && s.m_pLeafMapCoords && s.m_pLeafMapTexCoords) ? s.m_usLeafCount : 0;
			o.mapIndices.assign(s.m_pLeafMapIndices, s.m_pLeafMapIndices + n);
			o.clusterIndices.assign(n, 0); if (s.m_pLeafClusterIndices) o.clusterIndices.assign(s.m_pLeafClusterIndices, s.m_pLeafClusterIndices + n);
			o.centers.assign(s.m_pCenterCoords, s.m_pCenterCoords + n * 3);
			o.normals.assign(n * 3, 0.0f); if (s.m_pNormals) o.normals.assign(s.m_pNormals, s.m_pNormals + n * 3);
			o.colors.assign(n, 0xFFFFFFFFu); if (s.m_pColors) for (size_t i = 0; i < n; ++i) o.colors[i] = uint32_t(s.m_pColors[i]);
			o.texCoords.resize(n * 8); o.corners.resize(n * 16);
			for (size_t i = 0; i < n; ++i)
			{
				std::memcpy(&o.texCoords[i * 8], s.m_pLeafMapTexCoords[i], 8 * sizeof(float));
				std::memcpy(&o.corners[i * 16], s.m_pLeafMapCoords[i], 16 * sizeof(float));
			}
		}
	}

	// largest corner difference between SpeedTreeRT and the runtime rotation,
	// relative to the leaf size
	float CheckLeaves(CSpeedTreeRT& rt, CSpeedTreeRT::SGeometry& g, const m2tree::Tree& t)
	{
		const float dirs[][3] = { { 0, 1, 0 }, { -0.6f, 0.3f, -0.74f }, { 0.2f, -0.9f, 0.4f }, { 3.0f, 4.0f, -2.0f } };
		const float pos[3] = { 100, -50, 30 };
		float worst = 0;
		for (const auto& d : dirs)
		{
			CSpeedTreeRT::SetCamera(pos, d);
			const m2tree::CameraAngles cam = m2tree::CameraFromDirection(d);
			for (unsigned short l = 0; l < t.leaves.size(); ++l)
			{
				rt.GetGeometry(g, SpeedTree_LeafGeometry, -1, -1, short(l));
				const auto& s = g.m_sLeaves0;
				for (size_t i = 0; s.m_pLeafMapCoords && i < s.m_usLeafCount && i * 16 < t.leaves[l].corners.size(); ++i)
				{
					const float* ref = &t.leaves[l].corners[i * 16];
					float m9[9], r[16]; m2tree::LeafRotation(cam, m2tree::LeafAlpha(ref), m9); m2tree::RotateCorners(m9, ref, r);
					float size = 1e-6f;
					for (int k = 0; k < 16; ++k) if (k % 4 != 3) size = std::max(size, std::fabs(ref[k]));
					for (int k = 0; k < 16; ++k) if (k % 4 != 3) { const float e = std::fabs(r[k] - s.m_pLeafMapCoords[i][k]) / size; if (e > worst && std::getenv("M2TREE_DIAG")) std::fprintf(stderr, "    lod %u leaf %zu dir %d size %g rel %g\n", l, i, int(&d - dirs), size, e); worst = std::max(worst, e); }
				}
			}
		}
		return worst;
	}

	// SpeedTreeRT itself crashes inside Compute on some broken trees; such a tree
	// would crash the Windows client too, so it is skipped.
	bool SafeCompute(CSpeedTreeRT& rt, bool& crashed)
	{
		__try { crashed = false; return rt.Compute(nullptr, 1); }
		__except (1) { crashed = true; return false; }
	}

	int skipped = 0;

	bool Convert(const fs::path& in, const fs::path& out, float& leafError)
	{
		std::ifstream f(in, std::ios::binary);
		std::vector<unsigned char> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		CSpeedTreeRT rt;
		if (data.empty() || !rt.LoadTree(data.data(), unsigned(data.size())))
		{
			std::fprintf(stderr, "%s: load failed: %s\n", in.string().c_str(), S(CSpeedTreeRT::GetCurrentError()).c_str());
			return false;
		}
		rt.SetBranchLightingMethod(CSpeedTreeRT::LIGHT_STATIC);
		rt.SetLeafLightingMethod(CSpeedTreeRT::LIGHT_STATIC);
		rt.SetFrondLightingMethod(CSpeedTreeRT::LIGHT_STATIC);
		rt.SetBranchWindMethod(CSpeedTreeRT::WIND_NONE);
		rt.SetLeafWindMethod(CSpeedTreeRT::WIND_NONE);
		rt.SetFrondWindMethod(CSpeedTreeRT::WIND_NONE);
		rt.SetNumLeafRockingGroups(1);
		Stage("compute");
		bool crashed = false;
		if (!SafeCompute(rt, crashed))
		{
			if (crashed)
			{
				std::fprintf(stderr, "%s: SpeedTreeRT crashed in Compute, skipped\n", in.string().c_str());
				++skipped;
				return true;
			}
			std::fprintf(stderr, "%s: compute failed: %s\n", in.string().c_str(), S(CSpeedTreeRT::GetCurrentError()).c_str());
			return false;
		}
		rt.SetLeafRockingState(true);
		rt.SetLodLevel(1.0f);

		m2tree::Tree t;
		rt.GetBoundingBox(t.boundingBox);
		Stage("materials");
		const float* mats[3] = { rt.GetBranchMaterial(), rt.GetFrondMaterial(), rt.GetLeafMaterial() };
		for (int i = 0; i < 3; ++i)
			if (mats[i])
				std::memcpy(t.materials[i], mats[i], sizeof(t.materials[i]));
		t.leafLightingAdjustment = rt.GetLeafLightingAdjustment();
		Stage("size");
		rt.GetTreeSize(t.size, t.sizeVariance);
		Stage("textures");
		CSpeedTreeRT::STextures tex;
		rt.GetTextures(tex);
		t.branchTexture = S(tex.m_pBranchTextureFilename);
		t.hasComposite = tex.m_pCompositeFilename != nullptr; t.compositeTexture = S(tex.m_pCompositeFilename);
		t.hasSelfShadow = tex.m_pSelfShadowFilename != nullptr; t.selfShadowTexture = S(tex.m_pSelfShadowFilename);
		for (unsigned i = 0; i < tex.m_uiLeafTextureCount; ++i) t.leafTextures.push_back(S(tex.m_pLeafTextureFilenames[i]));
		for (unsigned i = 0; i < tex.m_uiFrondTextureCount; ++i) t.frondTextures.push_back(S(tex.m_pFrondTextureFilenames[i]));
		for (unsigned i = 0, n = rt.GetCollisionObjectCount(); i < n; ++i)
		{
			m2tree::Collision c; CSpeedTreeRT::ECollisionObjectType type;
			rt.GetCollisionObject(i, type, c.position, c.dimensions);
			c.type = uint32_t(type);
			t.collisions.push_back(c);
		}

		Stage("geometry");
		CSpeedTreeRT::SGeometry g;
		rt.GetGeometry(g);   // as SetupBuffers: everything at the current LOD first
		if (g.m_sLeaves1.m_bIsActive || g.m_sBillboard0.m_bIsActive || g.m_sBillboard1.m_bIsActive)
			std::fprintf(stderr, "%s: note: second leaf LOD or billboard active at LOD 1.0 (not stored)\n", in.string().c_str());
		Stage("branches");
		TakeIndexed(rt, g, false, t.branches);
		Stage("fronds");
		TakeIndexed(rt, g, true, t.fronds);
		Stage("leaves");
		TakeLeaves(rt, g, t);
		Stage("check");
		leafError = CheckLeaves(rt, g, t);
		if (std::getenv("M2TREE_DUMP"))   // corners of the first leaves for a few cameras, for finding the rotation
		{
			const float dirs[][3] = { { 1, 0, 0 }, { 0.70710678f, 0, 0.70710678f }, { 0, 0.70710678f, 0.70710678f }, { 0.6f, 0.48f, -0.64f } };
			const float p[3] = { 0, 0, 0 };
			for (const auto& d : dirs)
			{
				CSpeedTreeRT::SetCamera(p, d);
				rt.GetGeometry(g, SpeedTree_LeafGeometry, -1, -1, 0);
				for (int L = 0; L < 6 && L < g.m_sLeaves0.m_usLeafCount; ++L)
				{
					std::printf("D %g %g %g L %d c %d m %d :", d[0], d[1], d[2], L, g.m_sLeaves0.m_pLeafClusterIndices ? g.m_sLeaves0.m_pLeafClusterIndices[L] : -1, g.m_sLeaves0.m_pLeafMapIndices[L]);
					for (int k = 0; k < 16; ++k) if (k % 4 != 3) std::printf(" %.5f", g.m_sLeaves0.m_pLeafMapCoords[L][k]);
					std::printf("\n");
				}
			}
			std::exit(0);
		}

		Stage("write");
		fs::create_directories(out.parent_path());
		const auto bytes = m2tree::Write(t);
		m2tree::Tree back;
		if (!m2tree::Read(bytes.data(), bytes.size(), back)) { std::fprintf(stderr, "%s: read-back failed\n", in.string().c_str()); return false; }
		std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
		return true;
	}
}

int main(int argc, char** argv)
{
	if (argc != 3) { std::fprintf(stderr, "usage: m2tree_convert <in-folder> <out-folder>\n"); return 2; }
	CSpeedTreeRT::SetTextureFlip(true);
	CSpeedTreeRT::SetDropToBillboard(true);
	// static lighting is baked in Compute with the light the client sets once
	// (CSpeedTreeDirectX::SetRenderingDevice)
	const float light[] = { -0.707f, -0.300f, 0.707f, 1, 1, 1, 0.5f, 0.5f, 0.5f, 1, 1, 1, 0, 1, 0, 0 };
	CSpeedTreeRT::SetLightAttributes(0, light);
	CSpeedTreeRT::SetLightState(0, true);
	const fs::path inRoot = argv[1], outRoot = argv[2];
	int ok = 0, failed = 0;
	float worst = 0;
	for (const auto& e : fs::recursive_directory_iterator(inRoot))
	{
		if (!e.is_regular_file()) continue;
		std::string ext = e.path().extension().string();
		for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
		if (ext != ".spt") continue;
		fs::path out = outRoot / fs::relative(e.path(), inRoot);
		out.replace_extension(".m2tree");
		float err = 0;
		if (std::getenv("M2TREE_VERBOSE")) { std::fprintf(stderr, "%s\n", e.path().string().c_str()); std::fflush(stderr); }
		if (Convert(e.path(), out, err)) ++ok; else ++failed;
		if (err > 1e-2f) std::fprintf(stderr, "%s: leaf rotation differs by %g\n", e.path().string().c_str(), err);
		worst = std::max(worst, err);
	}
	ok -= skipped;
	std::printf("converted %d, skipped %d, failed %d, largest leaf corner difference %g\n", ok, skipped, failed, worst);
	return failed || worst > 1e-2f ? 1 : 0;
}
