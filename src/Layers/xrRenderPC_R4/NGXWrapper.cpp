#include "stdafx.h"

#include "NGXWrapper.h"

SLWrapper g_SLWrapper;

#define SL_APP_ID 231313132
#define SL_Features {  sl::kFeatureReflex, sl::kFeaturePCL, sl::kFeatureDLSS }
#define SL_RenderAPI sl::RenderAPI::eD3D11;
#define SL_Console false;

// PiP scopes: DLSS keeps a separate history per viewport (normal view, scope view, middle of the scope view)
static sl::ViewportHandle m_viewports[3] = { sl::ViewportHandle{ 0 }, sl::ViewportHandle{ 1 }, sl::ViewportHandle{ 2 } };
static sl::DLSSOptions s_dlss_options;
extern ENGINE_API int ps_pip_crop_dlss;

// Part of the screen along one axis that starts and ends on whole pixels in both resolutions
static bool lens_box_axis(u32 real, u32 target, float part, u32& in_pos, u32& in_size, u32& out_pos, u32& out_size)
{
    if (!real || !target)
        return false;
    u32 a = target, b = real;
    while (b)
    {
        const u32 c = a % b;
        a = b;
        b = c;
    }
    u32 step = target / a;
    while (step < 8)
        step *= 2;
    if (step > target / 6)
        return false;

    out_size = u32(float(target) * part / step + .5f) * step;
    out_pos = (target - out_size) / 2 / step * step;
    in_size = u32(u64(out_size) * real / target);
    in_pos = u32(u64(out_pos) * real / target);
    return true;
}

bool SLWrapper::LensBox(u32 (&in)[4], u32 (&out)[4])
{
    return lens_box_axis(Device.Real_Width, Device.Target_Width, .45f, in[0], in[2], out[0], out[2]) &&
        lens_box_axis(Device.Real_Height, Device.Target_Height, .75f, in[1], in[3], out[1], out[3]);
}

// Is the lens inside the box, and will it be when this picture is shown?
bool SLWrapper::LensInBox(const u32 (&out)[4]) const
{
    if (!ps_pip_crop_dlss || Device.m_LensRectFrame + 1 != Device.dwFrame)
        return false;

    // Needs more room to enter than to stay, so it doesn't switch back and forth
    const float room = m_bLensBox ? .01f : .035f;
    const float room_x = room + 2.f * Device.m_LensMoveX, room_y = room + 2.f * Device.m_LensMoveY;
    const float w = float(Device.Target_Width), h = float(Device.Target_Height);
    return Device.m_LensLeft - room_x >= out[0] / w && Device.m_LensRight + room_x <= (out[0] + out[2]) / w &&
        Device.m_LensTop - room_y >= out[1] / h && Device.m_LensBottom + room_y <= (out[1] + out[3]) / h;
}

void SLWrapper::SL_Init()
{
    sl::Preferences pref{};
    pref.showConsole = SL_Console;
    pref.logLevel = sl::LogLevel::eOff;
    pref.applicationId = SL_APP_ID;
    pref.renderAPI = SL_RenderAPI;

    sl::Feature myFeatures[] = SL_Features;
    pref.featuresToLoad = myFeatures;
    pref.numFeaturesToLoad = _countof(myFeatures);
    pref.flags = sl::PreferenceFlags::eUseFrameBasedResourceTagging;

    if (SL_SUCCEEDED(res, slInit(pref)))
    {
        Msg("- NV Streamline : SDK %s Initialized", sl::Version(SL_VERSION_MAJOR, SL_VERSION_MINOR, SL_VERSION_PATCH).toStr());
    }
    else
        Msg("! NV Streamline : Initialization failed [ %s ]", sl::getResultAsStr(res));

    if (SL_FAILED(res, slSetD3DDevice(HW.pDevice)))
        Msg("! NV Streamline : Failed to set D3DDevice [ %s ]", sl::getResultAsStr(res));
    else
        m_SLInit = true;
}

void SLWrapper::SL_Reflex_Init()
{
    DXGI_ADAPTER_DESC desc{};
    if (SUCCEEDED(HW.m_pAdapter->GetDesc(&desc)))
    {
        sl::AdapterInfo adapterInfo{};
        adapterInfo.deviceLUID = (uint8_t*)&desc.AdapterLuid;
        adapterInfo.deviceLUIDSizeInBytes = sizeof(LUID);
        if (SL_FAILED(res, slIsFeatureSupported(sl::kFeatureReflex, adapterInfo)))
        {
            Msg("! NV Streamline : Reflex is not supported [ %s ]", sl::getResultAsStr(res));
        }
        else
        {
            sl::ReflexState state{};
            if (SL_FAILED(res, slReflexGetState(state)))
            {
                Msg("! NV Streamline : Reflex can't get the current state [ %s ]", sl::getResultAsStr(res));
            }

            if (state.lowLatencyAvailable)
            {
                m_bReflexInit = true;
                Msg("- NV Streamline : Reflex low Latency available.");

                sl::ReflexOptions reflexOptions = {};

                switch (ps_ssfx_reflex)
                {
                case 0:
                    reflexOptions.mode = sl::eOff;
                    break;
                case 1:
                    reflexOptions.mode = sl::eLowLatency;
                    break;
                case 2:
                    reflexOptions.mode = sl::eLowLatencyWithBoost;
                    break;
                }

                reflexOptions.frameLimitUs = 0; // This is in microseconds. (1000.0f / 60.0f) - 0 disable
                reflexOptions.useMarkersToOptimize = true;
                if (SL_FAILED(res, slReflexSetOptions(reflexOptions)))
                {
                    Msg("- NV Streamline : Failed to set Reflex option [ %s ]", sl::getResultAsStr(res));
                }
            }
            else
                m_bReflexInit = false;
        }
    }
}


void SLWrapper::SL_DLSS_Init()
{
    if (m_bDlssInit)
        return;
    

    DXGI_ADAPTER_DESC desc{};
    if (SUCCEEDED(HW.m_pAdapter->GetDesc(&desc)))
    {
        sl::AdapterInfo adapterInfo{};
        adapterInfo.deviceLUID = (uint8_t*)&desc.AdapterLuid;
        adapterInfo.deviceLUIDSizeInBytes = sizeof(LUID);
        if (SL_FAILED(res, slIsFeatureSupported(sl::kFeatureDLSS, adapterInfo)))
        {
            Msg("! NV Streamline : DLSS is not supported [ %s ]", sl::getResultAsStr(res));
            return;
        }
        else
        {
            if (SL_FAILED(res, Update_DLSSOptions()))
            {
                Msg("! NV Streamline : Failed to set DLSS options [ %s ]", sl::getResultAsStr(res));
            }
            else
            {
                Msg("- NV Streamline : DLSS is available.");
            }
        }
    }
        
    m_bDlssInit = true;
}

sl::Result SLWrapper::Update_DLSSOptions()
{
    sl::DLSSOptions dlssOptions = {};

    // Set preferred Render Presets per Perf Quality Mode. These are typically set one time
    // and established while evaluating DLSS SR Image Quality for your Application.
    // It will be set to DSSPreset::eDefault if unspecified.
    // Please Refer to section 3.12 of the DLSS Programming Guide for details.
    dlssOptions.dlaaPreset = (sl::DLSSPreset)ps_r_dlsspreset_token;
    dlssOptions.ultraQualityPreset = (sl::DLSSPreset)ps_r_dlsspreset_token;
    dlssOptions.qualityPreset = (sl::DLSSPreset)ps_r_dlsspreset_token;
    dlssOptions.balancedPreset = (sl::DLSSPreset)ps_r_dlsspreset_token;
    dlssOptions.performancePreset = (sl::DLSSPreset)ps_r_dlsspreset_token;
    dlssOptions.ultraPerformancePreset = (sl::DLSSPreset)ps_r_dlsspreset_token;

    sl::DLSSMode Mode;

    extern u32 ps_r_upscaler_qual_token;

    switch (ps_r_upscaler_qual_token)
    {
    /*case 1:
        Mode = sl::DLSSMode::eUltraQuality;
        break;*/
    case 2:
        Mode = sl::DLSSMode::eMaxQuality;
        break;
    case 3:
        Mode = sl::DLSSMode::eBalanced;
        break;
    case 4:
        Mode = sl::DLSSMode::eMaxPerformance;
        break;
    case 5:
        Mode = sl::DLSSMode::eUltraPerformance;
        break;
    default:
        Mode = sl::DLSSMode::eDLAA;
    }
    
    dlssOptions.mode = Mode;
    dlssOptions.outputWidth = Device.Target_Width;
    dlssOptions.outputHeight = Device.Target_Height;
    dlssOptions.sharpness = 0; // SR_DEPRECATED_SHARPENING
    dlssOptions.colorBuffersHDR = RImplementation.o.dx11_hdr10 ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    dlssOptions.useAutoExposure = sl::Boolean::eTrue;
    dlssOptions.alphaUpscalingEnabled = sl::Boolean::eFalse; // experimental alpha upscaling, enable to upscale alpha channel of color texture
    
    m_bScopeReady = false;
    s_dlss_options = dlssOptions;
    slDLSSSetOptions(m_viewports[1], dlssOptions);
    return slDLSSSetOptions(m_viewports[0], dlssOptions);
}

void SLWrapper::SL_DLSS_Evaluate()
{
    if(!m_bDlssInit)
    {
        Msg("! NV Streamline : SL_DLSS_Evaluate() failed due an incorrect initialization.");
        return;
    }

    // PiP scopes: the first use of an instance creates it, which takes a moment. Do that along with the normal
    // view's instance (when a level loads), not on the first aim. The normal view then overwrites the output.
    const u32 view = Device.m_ViewIndex;
    CRenderTarget* target = RImplementation.Target;
    u32 in[4], out[4];
    const bool box = target->rt_lensAA && LensBox(in, out) && target->rt_lensAA->dwWidth == out[2] && target->rt_lensAA->dwHeight == out[3];
    if (!m_bScopeReady)
    {
        m_bScopeReady = true;
        if (box)
        {
            sl::DLSSOptions options = s_dlss_options;
            options.outputWidth = out[2];
            options.outputHeight = out[3];
            slDLSSSetOptions(m_viewports[2], options);
        }
        if (view == 0 && ps_r4_pip_scope_effects)
        {
            EvaluateView(1, true);
            if (box)
                EvaluateView(2, true);
        }
    }

    if (view == 1)
    {
        // The box doesn't move with the lens, so its history stays valid. Switching starts the other history over.
        const bool was_box = m_bLensBox;
        m_bLensBox = box && LensInBox(out);
        const bool reset = Device.m_ViewReset || was_box != m_bLensBox;
        if (m_bLensBox)
        {
            if (EvaluateView(2, reset))
            {
                HW.pContext->CopySubresourceRegion(target->rt_sceneAA->pSurface, 0, out[0], out[1], 0, target->rt_lensAA->pSurface, 0, nullptr);
                return;
            }
            m_bLensBox = false;
            EvaluateView(1, true);
            return;
        }
        EvaluateView(1, reset);
        return;
    }
    EvaluateView(view, false);
}

bool SLWrapper::EvaluateView(u32 view, bool reset)
{
    // Render and output area: the whole screen, or the box around the middle
    u32 in[4] = { 0, 0, Device.Real_Width, Device.Real_Height };
    u32 out[4] = { 0, 0, Device.Target_Width, Device.Target_Height };
    if (view == 2)
    {
        if (!LensBox(in, out))
            return false;
        out[0] = out[1] = 0; // has a texture of its own
    }

    const sl::ViewportHandle& m_viewport = m_viewports[view];

    sl::Constants consts = {};

    // Motion vectors are in parts of the screen, Streamline multiplies them with the size of the render area
    consts.mvecScale = { -float(Device.Real_Width) / in[2], -float(Device.Real_Height) / in[3] };
    consts.jitterOffset = { Device.HaltonJittering[Device.m_JitterIndex % 72].x, -Device.HaltonJittering[Device.m_JitterIndex % 72].y };

    consts.cameraNear = VIEWPORT_NEAR;
    consts.cameraFar = g_pGamePersistent->Environment().CurrentEnv->far_plane;
    consts.cameraFOV = deg2rad(Device.fFOV);
    
    // consts.cameraViewToClip
    // consts.clipToCameraView
    // consts.clipToPrevClip
    // consts.prevClipToClip
    //consts.cameraPinholeOffset = { 0.f, 0.f };
    //consts.cameraPos = { Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z };
    //consts.cameraUp = { Device.vCameraTop.x, Device.vCameraTop.y, Device.vCameraTop.z };
    //consts.cameraRight = { Device.vCameraRight.x, Device.vCameraRight.y, Device.vCameraRight.z };
    //consts.cameraFwd = { Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z };
    consts.cameraMotionIncluded = sl::Boolean::eTrue;
    
    consts.cameraAspectRatio = float(in[2]) / float(in[3]);
    consts.motionVectorsInvalidValue = FLT_MIN;
    consts.depthInverted = sl::Boolean::eFalse;
    consts.motionVectors3D = sl::Boolean::eFalse;
    consts.reset = reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    //consts.motionVectorsJittered = sl::Boolean::eTrue;
    //consts.motionVectorsDilated = sl::Boolean::eTrue;
    
    consts.minRelativeLinearDepthObjectSeparation = 40;

    if (SL_FAILED(result, slSetConstants(consts, *Device.PCL_currentFrame, m_viewport)))
    {
        // Handle error, check logs
    }

    CRenderTarget* pTarget = RImplementation.Target;

    sl::Resource colorIn = { sl::ResourceType::eTex2d, pTarget->rt_Generic_0->pSurface, 0 };
    sl::Resource colorOut = { sl::ResourceType::eTex2d, view == 2 ? pTarget->rt_lensAA->pSurface : pTarget->rt_sceneAA->pSurface, 0 };
    sl::Resource depth = { sl::ResourceType::eTex2d, pTarget->rt_tempzb->pSurface, 0 };
    sl::Resource mvec = { sl::ResourceType::eTex2d, pTarget->rt_ssfx_motion_vectors->pSurface, 0 };
    //sl::Resource mask = { sl::ResourceType::eTex2d, pTarget->rt_upscaled_test->pSurface, 0 };
    

    // sl::Extent is top, left, width, height
    sl::Extent renderExtent{ in[1], in[0], in[2], in[3] };
    sl::Extent fullExtent{ out[1], out[0], out[2], out[3] };

    sl::ResourceTag colorInTag = { &colorIn, sl::kBufferTypeScalingInputColor, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent };
    sl::ResourceTag colorOutTag = { &colorOut, sl::kBufferTypeScalingOutputColor, sl::ResourceLifecycle::eValidUntilPresent, &fullExtent };
    sl::ResourceTag depthTag = { &depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent };
    sl::ResourceTag mvecTag = { &mvec, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent };

    //sl::ResourceTag maskTag = { &mask, sl::kBufferTypeDisocclusionMask, sl::ResourceLifecycle::eValidUntilPresent, &renderExtent };
    // kBufferTypeInvalidDepthMotionHint
    // kBufferTypeAnimatedTextureHint

    // Tag
    sl::ResourceTag inputs[] = { colorInTag, colorOutTag, depthTag, mvecTag }; // maskTag
    slSetTagForFrame(*Device.PCL_currentFrame, m_viewport, inputs, _countof(inputs), HW.pContext);
    
    // Inform SL that DLSS should be injected at this point for the specific viewport
    const sl::BaseStructure* dlssinputs[] = { &m_viewport };
    if (SL_FAILED(result, slEvaluateFeature(sl::kFeatureDLSS, *Device.PCL_currentFrame, dlssinputs, _countof(dlssinputs), HW.pContext)))
    {
        Msg("! NV Streamline : Failed the DLSS evaluation [ %s ]", sl::getResultAsStr(result));
        return false;
    }
    return true;
}

void SLWrapper::SL_Shutdown()
{
    if (!m_SLInit)
        return;
 

    if (SL_FAILED(result, slShutdown()))
    {
        Msg("! NV Streamline : Failed to shutdown [ %s ]", sl::getResultAsStr(result));
    }
    else
    {
        Msg("- NV Streamline : Successful shutdown");
    }

    m_SLInit = false;
}

SLWrapper::~SLWrapper()
{
    SL_Shutdown();
}
