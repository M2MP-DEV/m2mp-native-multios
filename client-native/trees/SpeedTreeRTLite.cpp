// SPDX-License-Identifier: MIT
// SpeedTreeRT Lite: the SpeedTreeRT 1.6 interface on converted tree data.
//
// SpeedTreeRT.lib is a closed Windows-only binary. The build converts every
// .spt with it once (tools/m2tree_convert) into a .m2tree file that
// holds the geometry SpeedTreeRT computes for the client's fixed settings
// (static lighting, no wind, highest LOD). This runtime serves that data
// through the same class, so the wrapper and forest stay unchanged. Only the
// leaf cards are computed per frame: they turn towards the camera the way
// SpeedTreeRT does it (M2Tree.h, LeafRotation).
//
// Used outside Windows; on Windows with M2_SPEEDTREE_LITE for comparison.
// The private CTreeEngine pointer of CSpeedTreeRT holds the instance data;
// the other private members stay unused.
#include <cstddef>
#include <SpeedTreeRT.h>
#include "M2Tree.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace
{
	const float s_afZero[16] = {};
	std::string s_error = "no tree loaded";

	// camera of the last SetCamera call; a new generation invalidates leaf caches
	m2tree::CameraAngles s_camera;
	unsigned int s_cameraGeneration = 1;

	struct LeafCache
	{
		std::vector<float> alpha;           // per leaf, from the reference corners
		std::vector<float> corners;         // 16 per leaf for the current camera
		std::vector<const float*> cornerPtrs, texPtrs;
		unsigned int generation = 0;
	};

	// one loaded tree, shared by all its instances
	struct Model
	{
		m2tree::Tree tree;
		std::vector<LeafCache> leaves;      // per leaf LOD
		std::vector<std::vector<unsigned short>> branchLengths, frondLengths;
		std::vector<std::vector<const unsigned short*>> branchStrips, frondStrips;
		std::vector<const char*> leafTextureNames, frondTextureNames;
		// SGeometry colors are unsigned long, 8 bytes on Linux/macOS
		std::vector<unsigned long> branchColors, frondColors;
		std::vector<std::vector<unsigned long>> leafColors;

		void Prepare()
		{
			auto strips = [](const m2tree::Indexed& x, std::vector<std::vector<unsigned short>>& lengths, std::vector<std::vector<const unsigned short*>>& ptrs)
			{
				lengths.resize(x.lods.size());
				ptrs.resize(x.lods.size());
				for (size_t l = 0; l < x.lods.size(); ++l)
					for (const auto& s : x.lods[l])
					{
						lengths[l].push_back(static_cast<unsigned short>(s.size()));
						ptrs[l].push_back(s.data());
					}
			};
			strips(tree.branches, branchLengths, branchStrips);
			strips(tree.fronds, frondLengths, frondStrips);
			branchColors.assign(tree.branches.colors.begin(), tree.branches.colors.end());
			frondColors.assign(tree.fronds.colors.begin(), tree.fronds.colors.end());

			leaves.resize(tree.leaves.size());
			leafColors.resize(tree.leaves.size());
			for (size_t l = 0; l < tree.leaves.size(); ++l)
			{
				const auto& src = tree.leaves[l];
				auto& c = leaves[l];
				const size_t n = src.mapIndices.size();
				leafColors[l].assign(src.colors.begin(), src.colors.end());
				c.alpha.resize(n);
				c.corners.resize(n * 16);
				c.cornerPtrs.resize(n);
				c.texPtrs.resize(n);
				for (size_t i = 0; i < n; ++i)
				{
					c.alpha[i] = m2tree::LeafAlpha(&src.corners[i * 16]);
					c.cornerPtrs[i] = &c.corners[i * 16];
					c.texPtrs[i] = &src.texCoords[i * 8];
				}
			}
			for (const auto& s : tree.leafTextures) leafTextureNames.push_back(s.c_str());
			for (const auto& s : tree.frondTextures) frondTextureNames.push_back(s.c_str());
		}

		// leaf corners for the current camera, computed once per camera change
		const LeafCache& Leaves(size_t lod)
		{
			LeafCache& c = leaves[lod];
			if (c.generation != s_cameraGeneration)
			{
				const auto& src = tree.leaves[lod];
				float m9[9];
				for (size_t i = 0; i < c.alpha.size(); ++i)
				{
					m2tree::LeafRotation(s_camera, c.alpha[i], m9);
					m2tree::RotateCorners(m9, &src.corners[i * 16], &c.corners[i * 16]);
				}
				c.generation = s_cameraGeneration;
			}
			return c;
		}
	};
}

// declared (but never defined) by SpeedTreeRT.h; here the per-instance state
class CTreeEngine
{
public:
	std::shared_ptr<Model> model;
	float position[3]{};
};

namespace
{
	void FillIndexed(CSpeedTreeRT::SGeometry::SIndexed& s, const m2tree::Indexed& x, const std::vector<unsigned long>& colors,
		const std::vector<std::vector<unsigned short>>& lengths, const std::vector<std::vector<const unsigned short*>>& strips, short lod)
	{
		s.m_usVertexCount = x.vertexCount;
		s.m_pColors = colors.empty() ? nullptr : colors.data();
		s.m_pCoords = x.coords.empty() ? nullptr : x.coords.data();
		s.m_pNormals = x.normals.empty() ? nullptr : x.normals.data();
		s.m_pTexCoords0 = x.tex0.empty() ? nullptr : x.tex0.data();
		s.m_pTexCoords1 = x.tex1.empty() ? nullptr : x.tex1.data();
		s.m_pBinormals = s.m_pTangents = s.m_pWindWeights = nullptr;
		s.m_pWindMatrixIndices = nullptr;
		if (lod < 0) lod = 0;
		if (static_cast<size_t>(lod) < x.lods.size() && x.vertexCount > 0)
		{
			s.m_nDiscreteLodLevel = lod;
			s.m_usNumStrips = static_cast<unsigned short>(strips[lod].size());
			s.m_pStripLengths = lengths[lod].empty() ? nullptr : lengths[lod].data();
			s.m_pStrips = strips[lod].empty() ? nullptr : const_cast<const unsigned short**>(strips[lod].data());
		}
		else
		{
			s.m_nDiscreteLodLevel = -1;
			s.m_usNumStrips = 0;
			s.m_pStripLengths = nullptr;
			s.m_pStrips = nullptr;
		}
	}
}

CSpeedTreeRT::SGeometry::SIndexed::SIndexed() { std::memset(static_cast<void*>(this), 0, sizeof(*this)); m_nDiscreteLodLevel = -1; }
CSpeedTreeRT::SGeometry::SIndexed::~SIndexed() {}
CSpeedTreeRT::SGeometry::SLeaf::SLeaf() { std::memset(static_cast<void*>(this), 0, sizeof(*this)); m_nDiscreteLodLevel = -1; }
CSpeedTreeRT::SGeometry::SLeaf::~SLeaf() {}
CSpeedTreeRT::SGeometry::SBillboard::SBillboard() { std::memset(static_cast<void*>(this), 0, sizeof(*this)); }
CSpeedTreeRT::SGeometry::SBillboard::~SBillboard() {}
CSpeedTreeRT::SGeometry::SGeometry() : m_fBranchAlphaTestValue(0), m_fFrondAlphaTestValue(0) {}
CSpeedTreeRT::SGeometry::~SGeometry() {}
CSpeedTreeRT::STextures::STextures() { std::memset(static_cast<void*>(this), 0, sizeof(*this)); }
CSpeedTreeRT::STextures::~STextures() {}

void* CSpeedTreeRT::operator new(size_t nSize) { void* p = std::malloc(nSize ? nSize : 1); if (!p) throw std::bad_alloc(); return p; }
void* CSpeedTreeRT::operator new[](size_t nSize) { return operator new(nSize); }
void CSpeedTreeRT::operator delete(void* pRawMemory) { std::free(pRawMemory); }
void CSpeedTreeRT::operator delete[](void* pRawMemory) { std::free(pRawMemory); }

CSpeedTreeRT::CSpeedTreeRT()
{
	std::memset(static_cast<void*>(this), 0, sizeof(*this));
	m_pEngine = new CTreeEngine;
}

CSpeedTreeRT::~CSpeedTreeRT() { delete m_pEngine; }

bool CSpeedTreeRT::LoadTree(const char*)
{
	s_error = "trees are read from memory only";
	return false;
}

bool CSpeedTreeRT::LoadTree(const unsigned char* pBlock, unsigned int nNumBytes)
{
	auto model = std::make_shared<Model>();
	if (!pBlock || !m2tree::Read(pBlock, nNumBytes, model->tree))
	{
		s_error = "not a valid .m2tree file";
		return false;
	}
	model->Prepare();
	m_pEngine->model = std::move(model);
	return true;
}

// the geometry was computed by the converter with the client's settings
bool CSpeedTreeRT::Compute(const float*, unsigned int, bool) { return m_pEngine->model != nullptr; }

CSpeedTreeRT* CSpeedTreeRT::MakeInstance()
{
	if (!m_pEngine->model)
		return nullptr;
	auto* p = new CSpeedTreeRT;
	p->m_pEngine->model = m_pEngine->model;
	return p;
}

void CSpeedTreeRT::DeleteTransientData() {}

const float* CSpeedTreeRT::GetTreePosition() const { return m_pEngine->position; }
void CSpeedTreeRT::SetTreePosition(float x, float y, float z) { m_pEngine->position[0] = x; m_pEngine->position[1] = y; m_pEngine->position[2] = z; }

void CSpeedTreeRT::GetTreeSize(float& fSize, float& fVariance) const
{
	const auto& m = m_pEngine->model;
	fSize = m ? m->tree.size : 0.0f;
	fVariance = m ? m->tree.sizeVariance : 0.0f;
}

// the converted geometry has the size stored in the .spt; the client never
// overrides it (CSpeedTreeWrapper::LoadTree passes -1)
void CSpeedTreeRT::SetTreeSize(float, float) {}

void CSpeedTreeRT::GetBoundingBox(float* pBounds) const
{
	if (!pBounds) return;
	if (m_pEngine->model) std::memcpy(pBounds, m_pEngine->model->tree.boundingBox, 6 * sizeof(float));
	else std::memset(pBounds, 0, 6 * sizeof(float));
}

void CSpeedTreeRT::SetBranchLightingMethod(ELightingMethod) {}
void CSpeedTreeRT::SetLeafLightingMethod(ELightingMethod) {}
void CSpeedTreeRT::SetFrondLightingMethod(ELightingMethod) {}
float CSpeedTreeRT::GetLeafLightingAdjustment() const { return m_pEngine->model ? m_pEngine->model->tree.leafLightingAdjustment : 0.0f; }
void CSpeedTreeRT::SetLightState(unsigned int, bool) {}
void CSpeedTreeRT::SetLightAttributes(unsigned int, const float*) {}
const float* CSpeedTreeRT::GetBranchMaterial() const { return m_pEngine->model ? m_pEngine->model->tree.materials[0] : s_afZero; }
const float* CSpeedTreeRT::GetFrondMaterial() const { return m_pEngine->model ? m_pEngine->model->tree.materials[1] : s_afZero; }
const float* CSpeedTreeRT::GetLeafMaterial() const { return m_pEngine->model ? m_pEngine->model->tree.materials[2] : s_afZero; }

void CSpeedTreeRT::SetCamera(const float*, const float* pDirection)
{
	if (!pDirection) return;
	s_camera = m2tree::CameraFromDirection(pDirection);
	if (++s_cameraGeneration == 0) s_cameraGeneration = 1;
}

void CSpeedTreeRT::SetTime(float) {}
#ifdef _WIN64 // the header follows Tieru's x64 DLL here
void CSpeedTreeRT::SetNumWindMatrices(int) {}
#else
void CSpeedTreeRT::SetNumWindMatrices(unsigned int) {}
#endif
void CSpeedTreeRT::SetLeafRockingState(bool) {}
void CSpeedTreeRT::SetNumLeafRockingGroups(unsigned int) {}
void CSpeedTreeRT::SetLeafWindMethod(EWindMethod) {}
void CSpeedTreeRT::SetBranchWindMethod(EWindMethod) {}
void CSpeedTreeRT::SetFrondWindMethod(EWindMethod) {}
float CSpeedTreeRT::SetWindStrength(float, float, float) { return 0; }
void CSpeedTreeRT::SetDropToBillboard(bool) {}
void CSpeedTreeRT::SetLodLevel(float) {}

unsigned short CSpeedTreeRT::GetNumBranchLodLevels() const { return m_pEngine->model ? static_cast<unsigned short>(m_pEngine->model->tree.branches.lods.size()) : 0; }
unsigned short CSpeedTreeRT::GetNumFrondLodLevels() const { return m_pEngine->model ? static_cast<unsigned short>(m_pEngine->model->tree.fronds.lods.size()) : 0; }
unsigned short CSpeedTreeRT::GetNumLeafLodLevels() const { return m_pEngine->model ? static_cast<unsigned short>(m_pEngine->model->tree.leaves.size()) : 0; }

void CSpeedTreeRT::GetGeometry(SGeometry& g, unsigned long ulBitVector, short sBranchLod, short sFrondLod, short sLeafLod)
{
	Model* m = m_pEngine->model.get();
	if (!m) return;
	const m2tree::Tree& t = m->tree;

	if (ulBitVector & SpeedTree_BranchGeometry)
	{
		FillIndexed(g.m_sBranches, t.branches, m->branchColors, m->branchLengths, m->branchStrips, sBranchLod);
		g.m_fBranchAlphaTestValue = t.branches.alphaTest;
	}
	if (ulBitVector & SpeedTree_FrondGeometry)
	{
		FillIndexed(g.m_sFronds, t.fronds, m->frondColors, m->frondLengths, m->frondStrips, sFrondLod);
		g.m_fFrondAlphaTestValue = t.fronds.alphaTest;
	}
	if (ulBitVector & SpeedTree_LeafGeometry)
	{
		// highest LOD unless overridden; the second leaf set only blends LODs
		g.m_sLeaves1.m_bIsActive = false;
		g.m_sLeaves1.m_nDiscreteLodLevel = -1;
		g.m_sLeaves1.m_usLeafCount = 0;
		SGeometry::SLeaf& s = g.m_sLeaves0;
		const short lod = sLeafLod < 0 ? 0 : sLeafLod;
		if (static_cast<size_t>(lod) < t.leaves.size())
		{
			const m2tree::LeafLod& src = t.leaves[lod];
			const LeafCache& c = m->Leaves(lod);
			const size_t n = src.mapIndices.size();
			s.m_bIsActive = sLeafLod < 0 ? (lod == 0 && src.active) : src.active;
			s.m_fAlphaTestValue = src.alphaTest;
			s.m_nDiscreteLodLevel = lod;
			s.m_usLeafCount = static_cast<unsigned short>(n);
			s.m_pLeafMapIndices = n ? src.mapIndices.data() : nullptr;
			s.m_pLeafClusterIndices = n ? src.clusterIndices.data() : nullptr;
			s.m_pCenterCoords = n ? src.centers.data() : nullptr;
			s.m_pLeafMapTexCoords = n ? const_cast<const float**>(c.texPtrs.data()) : nullptr;
			s.m_pLeafMapCoords = n ? const_cast<const float**>(c.cornerPtrs.data()) : nullptr;
			s.m_pColors = n ? m->leafColors[lod].data() : nullptr;
			s.m_pNormals = n ? src.normals.data() : nullptr;
		}
		else
		{
			s.m_bIsActive = false;
			s.m_nDiscreteLodLevel = -1;
			s.m_usLeafCount = 0;
		}
		s.m_pBinormals = s.m_pTangents = s.m_pWindWeights = nullptr;
		s.m_pWindMatrixIndices = nullptr;
	}
	if (ulBitVector & SpeedTree_BillboardGeometry)
	{
		// the client stays at the highest LOD, where SpeedTreeRT shows no billboard
		g.m_sBillboard0.m_bIsActive = false;
		g.m_sBillboard1.m_bIsActive = false;
		g.m_sHorizontalBillboard.m_bIsActive = false;
	}
}

void CSpeedTreeRT::GetTextures(STextures& s) const
{
	std::memset(static_cast<void*>(&s), 0, sizeof(s));
	Model* m = m_pEngine->model.get();
	if (!m) return;
	const m2tree::Tree& t = m->tree;
	s.m_pBranchTextureFilename = t.branchTexture.c_str();
	s.m_uiLeafTextureCount = static_cast<unsigned int>(m->leafTextureNames.size());
	s.m_pLeafTextureFilenames = m->leafTextureNames.empty() ? nullptr : m->leafTextureNames.data();
	s.m_uiFrondTextureCount = static_cast<unsigned int>(m->frondTextureNames.size());
	s.m_pFrondTextureFilenames = m->frondTextureNames.empty() ? nullptr : m->frondTextureNames.data();
	s.m_pCompositeFilename = t.hasComposite ? t.compositeTexture.c_str() : nullptr;
	s.m_pSelfShadowFilename = t.hasSelfShadow ? t.selfShadowTexture.c_str() : nullptr;
}

void CSpeedTreeRT::SetTextureFlip(bool) {}
const char* CSpeedTreeRT::GetCurrentError() { return s_error.c_str(); }

unsigned int CSpeedTreeRT::GetCollisionObjectCount()
{
	return m_pEngine->model ? static_cast<unsigned int>(m_pEngine->model->tree.collisions.size()) : 0;
}

void CSpeedTreeRT::GetCollisionObject(unsigned int nIndex, ECollisionObjectType& eType, float* pPosition, float* pDimensions)
{
	const m2tree::Collision* c = nullptr;
	if (m_pEngine->model && nIndex < m_pEngine->model->tree.collisions.size())
		c = &m_pEngine->model->tree.collisions[nIndex];
	eType = c ? ECollisionObjectType(c->type) : CO_SPHERE;
	if (pPosition) { if (c) std::memcpy(pPosition, c->position, 3 * sizeof(float)); else std::memset(pPosition, 0, 3 * sizeof(float)); }
	if (pDimensions) { if (c) std::memcpy(pDimensions, c->dimensions, 3 * sizeof(float)); else std::memset(pDimensions, 0, 3 * sizeof(float)); }
}
