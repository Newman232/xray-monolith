#ifndef	dx10StateManager_included
#define	dx10StateManager_included
#pragma once

class dx10StateManager
{
public:
	dx10StateManager();
	~dx10StateManager();

	//	Set all states to default
	void Reset();
	//	Sends states to DX10 runtime, creates new state objects if nesessary
	void Apply();

	//	Unmaps all constant bindings.
	void UnmapConstants();

	//	Set appropriate state. The fastest method. Prefer this code.
	void SetRasterizerState(ID3DRasterizerState* pRState);
	void SetDepthStencilState(ID3DDepthStencilState* pDSState);
	void SetBlendState(ID3DBlendState* pBlendState);
	void SetStencilRef(UINT uiStencilRef);
	void SetAlphaRef(UINT uiAlphaRef);

	void BindAlphaRef(R_constant* C);

	//	The slowest (but finer) method
	//	Can create state objects in runtime
	//	These functions accept only DX9 style constants
	//	Don't use these directly. Only via RCache to allow it
	//	to route calls to DX9
	//	TODO: replace u32 with appropriate DX9 enums to avoid confusion
	void SetStencil(u32 Enable, u32 Func, u32 Ref, u32 Mask, u32 WriteMask, u32 Fail, u32 Pass, u32 ZFail);
	void SetDepthFunc(u32 Func);
	void SetDepthEnable(u32 Enable);
	void SetDepthWriteEnable(u32 Enable);
	void SetColorWriteEnable(u32 WriteMask);
	void SetFillMode(u32 Mode);
	void SetCullMode(u32 Mode);
	void SetMultisample(u32 Enable);
	void SetSampleMask(u32 Mask);
	void SetBlendFactor(float Factor);

	void EnableScissoring(BOOL bEnable = TRUE);

	//	Functions which override value even if new state was set up.
	//	Reset value to current state's value if override is disabled.
	void OverrideScissoring(bool bOverride = true, BOOL bValue = TRUE);

	//	PiP scopes: the lens only shows a strip of the scope view. While the crop is on, everything drawn with a
	//	viewport shaped like the screen is limited to that strip. Shadow maps and other targets are left alone.
	void SetViewport(const D3D_VIEWPORT& VP);
	void SetLensCrop(bool bEnable, float fLeft = 0.f, float fRight = 1.f);
	void ApplyLensCrop();
	bool IsLensCrop() const { return m_bLensCrop; }
	float LensCropLeft() const { return m_fLensLeft; }
	float LensCropRight() const { return m_fLensRight; }

private:
	//	Swaps m_pRState for a variant whose DepthClipEnable matches r3_depth_clip.
	void ApplyDepthClipOverride();

	void ValidateRDesc();
	void ValidateDSDesc();
	void ValidateBDesc();

private:
	//	All states are supposed to live along all application lifetime
	ID3DRasterizerState* m_pRState; //	Weak link
	ID3DDepthStencilState* m_pDepthStencilState; //	Weak link
	ID3DBlendState* m_pBlendState; //	Weak link

	UINT m_uiStencilRef;
	UINT m_uiAlphaRef;

	//	If will need more constants create support class instead
	R_constant* m_cAlphaRef;

	//	Appropriate state should be applied
	bool m_bRSNeedApply;
	bool m_bDSSNeedApply;
	bool m_bBSNeedApply;

	//	Appropriate state is invalid. 
	//	Get a new state from cache by description before apply.
	bool m_bRSChanged;
	bool m_bDSSChanged;
	bool m_bBSChanged;

	//	Appropriate description is invalid.
	//	Init description before changing.
	bool m_bRDInvalid;
	bool m_bDSDInvalid;
	bool m_bBDInvalid;

	//	Cached state descriptions
	//	Valid only if *Valid flag is set
	D3D_RASTERIZER_DESC m_RDesc;
	D3D_DEPTH_STENCIL_DESC m_DSDesc;
	D3D_BLEND_DESC m_BDesc;

	bool m_bOverrideScissoring;
	BOOL m_bOverrideScissoringValue;
	UINT m_uiSampleMask;
	FLOAT m_BlendFactor[4];

	bool m_bLensCrop = false; // wanted
	bool m_bLensScissor = false; // applies to the current viewport
	float m_fLensLeft = 0.f;
	float m_fLensRight = 1.f;
	D3D_VIEWPORT m_Viewport = {};
};

extern dx10StateManager StateManager;

//	PiP scopes: for passes that don't draw to the screen area they have a viewport for
class CLensCropPause
{
	bool m_bPaused;

public:
	CLensCropPause() : m_bPaused(StateManager.IsLensCrop())
	{
		if (m_bPaused) StateManager.SetLensCrop(false, StateManager.LensCropLeft(), StateManager.LensCropRight());
	}

	~CLensCropPause()
	{
		if (m_bPaused) StateManager.SetLensCrop(true, StateManager.LensCropLeft(), StateManager.LensCropRight());
	}
};

#endif	//	dx10StateManager_included
