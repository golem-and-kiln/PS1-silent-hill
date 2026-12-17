#include "game.h"

#include <psyq/libpad.h>

#include "bodyprog/math/math.h"
#include "bodyprog/screen/screen_data.h"
#include "bodyprog/screen/screen_draw.h"
#include "bodyprog/sys/joy.h"
#ifdef SH_PC_PORT
#include <SDL_keyboard.h>
#include <SDL_mouse.h>
#include <SDL_scancode.h>
#include <SDL_gamecontroller.h>
#include <PsyX/PsyX_public.h>
extern int PsyX_RawControllerButtonHeld(int sdlGameControllerButton);
#include "pc_config.h"
#endif

void Joy_Init(void) // 0x8003441C
{
    PadInitDirect(&g_GameWork.rawController, g_Controller1);
    PadStartCom();
}

void Joy_ReadP1(void) // 0x80034450
{
    s_ControllerData* cont;

    cont = &g_GameWork.controllers[0];

    // NOTE: `memcpy` is close, reads `rawController` as two `s32`s, but doesn't give match.
    // memcpy(&cont->analogController, &g_GameWork.rawController, sizeof(s_AnalogController));

    *(s32*)&cont->analogController        = *(s32*)&g_GameWork.rawController;
    *(s32*)&cont->analogController.rightX = *(s32*)&g_GameWork.rawController.rightX;

    // Alternate
    // ((s32*)&cont->analogController)[0] = ((s32*)&g_GameWork.rawController)[0];
    // ((s32*)&cont->analogController)[1] = ((s32*)&g_GameWork.rawController)[1];
}

void Joy_Update(void) // 0x8003446C
{
    Joy_ReadP1();
    Joy_ControllerDataUpdate();
}

void Joy_ControllerDataUpdate(void) // 0x80034494
{
    #define CONTROLLER_COUNT             2
    #define PULSE_INITIAL_INTERVAL_TICKS (TICKS_PER_SECOND / 2)
    #define PULSE_INTERVAL_TICKS         (PULSE_INITIAL_INTERVAL_TICKS / 10)

    s_ControllerData* cont;
    s32               i;
    s32               prevBtnsHeld;
    s32               pulseTicks;
    s32               btnsPulsed;

    // Update controller button flags.
    for (i = CONTROLLER_COUNT, cont = g_Controller0; i > 0; i--, cont++)
    {
        prevBtnsHeld = cont->heldBtnFlags;

        // Update held button flags.
        if (cont->analogController.status == 0xFF)
        {
            cont->heldBtnFlags = ControllerFlag_None;
        }
        else
        {
            cont->heldBtnFlags = ~cont->analogController.digitalButtons & 0xFFFF;
        }

#ifdef SH_PC_PORT
        if (cont == g_Controller0)
        {
            extern int g_PcQuickOptionsActive;
            extern int g_PcMapPromptActive;
            extern int g_PcConsoleInputActive;
            extern int g_PcConsoleSwallowInput;
            extern int Pc_DebugMenu_IsOpen(void);
            extern int Pc_DebugMenu_IsTunerMode(void);
            extern int Pc_BindPanel_IsOpen(void);
            extern int Pc_MouseCursor_PuzzleActive(void);
            extern unsigned int Pc_MouseCursor_BoundPadBits(void);
            extern unsigned short g_cfg_mouseButtonMask[8];
            extern const unsigned char* g_sdlKeyboardState;
            static int    s_returnHeldInGameplay      = 0;
            static int    s_returnMenuLatch           = 0;
            static int    s_padInteractHeldInGameplay = 0;
            static int    s_padInteractMenuLatch      = 0;
            static int    s_padInteractBind           = -2;
            static int    s_padBHeldInGameplay        = 0;
            static int    s_padBMenuLatch             = 0;
            static int    s_padCircleBind             = -2;
            static SDL_Scancode s_keyCircleSc         = SDL_SCANCODE_UNKNOWN;
            static int    s_padInteractGen            = -1;
            static Uint32 s_mouseMenuLatch            = 0;

            if (s_padInteractBind == -2 || s_padInteractGen != g_PcBindsGen)
            {
                s_padInteractGen  = g_PcBindsGen;
                s_padInteractBind = (g_PcConfig.altcam.padInteract[0] != '\0')
                                        ? PsyX_LookupGameControllerMapping(g_PcConfig.altcam.padInteract, -1)
                                        : -1;
                s_padCircleBind   = (g_PcConfig.altcam.padCircle[0] != '\0')
                                        ? PsyX_LookupGameControllerMapping(g_PcConfig.altcam.padCircle, -1)
                                        : -1;
                s_keyCircleSc     = (g_PcConfig.altcam.keyCircle[0] != '\0')
                                        ? SDL_GetScancodeFromName(g_PcConfig.altcam.keyCircle)
                                        : SDL_SCANCODE_UNKNOWN;
            }

            int inGameplay = (g_GameWork.gameState == GameState_InGame &&
                              g_SysWork.sysState == SysState_Gameplay &&
                              !g_PcQuickOptionsActive &&
                              !g_PcMapPromptActive &&
                              !Pc_DebugMenu_IsOpen() &&
                              !Pc_DebugMenu_IsTunerMode() &&
                              !Pc_BindPanel_IsOpen());
            int inMapEventNoCursor = (g_GameWork.gameState == GameState_MapEvent &&
                                      !Pc_MouseCursor_PuzzleActive() &&
                                      !g_PcQuickOptionsActive &&
                                      !g_PcMapPromptActive &&
                                      !Pc_DebugMenu_IsOpen() &&
                                      !Pc_DebugMenu_IsTunerMode() &&
                                      !Pc_BindPanel_IsOpen());
            int inConsoleOrBind = (g_PcConsoleInputActive || g_PcConsoleSwallowInput || Pc_BindPanel_IsOpen());
            int retHeld = (!inConsoleOrBind && g_sdlKeyboardState != NULL &&
                           (g_sdlKeyboardState[SDL_SCANCODE_RETURN] || g_sdlKeyboardState[SDL_SCANCODE_KP_ENTER]));
            int padInteractHeld = (!inConsoleOrBind && s_padInteractBind >= 0 &&
                                   PsyX_RawControllerBindHeld(s_padInteractBind));
            int padBHeld        = (!inConsoleOrBind &&
                                   PsyX_RawControllerButtonHeld(SDL_CONTROLLER_BUTTON_B));
            const Uint32 curMb = SDL_GetMouseState(NULL, NULL);
            int mbIdx;

            for (mbIdx = 1; mbIdx <= 5; mbIdx++)
            {
                if (!(curMb & SDL_BUTTON(mbIdx)))
                {
                    s_mouseMenuLatch &= ~SDL_BUTTON(mbIdx);
                }
            }

            if (!retHeld)
            {
                s_returnHeldInGameplay = 0;
                s_returnMenuLatch      = 0;
            }
            if (!padInteractHeld)
            {
                s_padInteractHeldInGameplay = 0;
                s_padInteractMenuLatch      = 0;
            }
            if (!padBHeld)
            {
                s_padBHeldInGameplay = 0;
                s_padBMenuLatch      = 0;
            }

            if (!inGameplay)
            {
                for (mbIdx = 1; mbIdx <= 5; mbIdx++)
                {
                    if (curMb & SDL_BUTTON(mbIdx))
                    {
                        s_mouseMenuLatch |= SDL_BUTTON(mbIdx);
                    }
                }

                /* Pointer-driven menus handle Left/Right mouse clicks via hit-testing,
                 * so strip raw Mouse1/Mouse2 pad bits everywhere except non-cursor
                 * MapEvent screens. */
                if (!inMapEventNoCursor)
                {
                    cont->heldBtnFlags &= ~Pc_MouseCursor_BoundPadBits();
                }
                else
                {
                    if (curMb & SDL_BUTTON(SDL_BUTTON_RIGHT))
                    {
                        cont->heldBtnFlags |= g_GameWorkPtr->config.controllerConfig.cancel;
                    }
                }

                /* Map A / D to D-Pad Left / Right across all menus, inventory,
                 * options, puzzles, and map screens so WASD navigates 4-way. */
                if (!inConsoleOrBind && g_sdlKeyboardState != NULL)
                {
                    if (g_sdlKeyboardState[SDL_SCANCODE_A])
                    {
                        cont->heldBtnFlags = (cont->heldBtnFlags & ~ControllerFlag_L1) | ControllerFlag_DpadLeft;
                    }
                    if (g_sdlKeyboardState[SDL_SCANCODE_D])
                    {
                        cont->heldBtnFlags = (cont->heldBtnFlags & ~ControllerFlag_R1) | ControllerFlag_DpadRight;
                    }
                }

                /* Make Enter (Return) act as Confirm (enter) in all menus. */
                if (retHeld)
                {
                    if (!s_returnHeldInGameplay)
                    {
                        s_returnMenuLatch  = 1;
                        cont->heldBtnFlags = (cont->heldBtnFlags & ~ControllerFlag_Start) |
                                             g_GameWorkPtr->config.controllerConfig.enter;
                    }
                    else
                    {
                        cont->heldBtnFlags &= ~ControllerFlag_Start;
                    }
                }

                /* Make physical controller pad_interact (default A) confirm menus. */
                if (padInteractHeld && !s_padInteractHeldInGameplay)
                {
                    s_padInteractMenuLatch = 1;
                    cont->heldBtnFlags    |= g_GameWorkPtr->config.controllerConfig.enter;
                }

                /* Make physical controller B reliably cancel/close menus, and keep
                 * Flashlight (pad_circle, default Y) from triggering Circle/Cancel in menus. */
                if (s_padCircleBind >= 0 &&
                    s_padCircleBind != SDL_CONTROLLER_BUTTON_B &&
                    PsyX_RawControllerBindHeld(s_padCircleBind) &&
                    !padBHeld)
                {
                    int kbCircleHeld = (!inConsoleOrBind && g_sdlKeyboardState != NULL &&
                                        s_keyCircleSc != SDL_SCANCODE_UNKNOWN &&
                                        g_sdlKeyboardState[s_keyCircleSc]);
                    if (!kbCircleHeld)
                    {
                        cont->heldBtnFlags &= ~ControllerFlag_Circle;
                    }
                }
                if (padBHeld && !s_padBHeldInGameplay)
                {
                    s_padBMenuLatch     = 1;
                    cont->heldBtnFlags |= g_GameWorkPtr->config.controllerConfig.cancel;
                }
            }
            else
            {
                /* Keep mouse buttons pressed while leaving a menu suppressed in gameplay
                 * until physically released so menu clicks/right-clicks cannot fire or aim. */
                for (mbIdx = 1; mbIdx <= 5; mbIdx++)
                {
                    if (s_mouseMenuLatch & SDL_BUTTON(mbIdx))
                    {
                        unsigned int m = g_cfg_mouseButtonMask[mbIdx];
                        if (m & ControllerFlag_DpadUp)    m |= ControllerFlag_LStickUp;
                        if (m & ControllerFlag_DpadDown)  m |= ControllerFlag_LStickDown;
                        if (m & ControllerFlag_DpadLeft)  m |= ControllerFlag_LStickLeft;
                        if (m & ControllerFlag_DpadRight) m |= ControllerFlag_LStickRight;
                        cont->heldBtnFlags &= ~m;
                    }
                }

                if (retHeld)
                {
                    if (s_returnMenuLatch)
                    {
                        cont->heldBtnFlags &= ~ControllerFlag_Start;
                    }
                    else
                    {
                        s_returnHeldInGameplay = 1;
                    }
                }

                if (padInteractHeld && !s_padInteractMenuLatch)
                {
                    s_padInteractHeldInGameplay = 1;
                }

                if (padBHeld && !s_padBMenuLatch)
                {
                    s_padBHeldInGameplay = 1;
                }

                /* Isolate physical controller D-Pad from gameplay movement (used by Quick Slots 1-4)
                 * while keeping keyboard W/S/A/D and Arrow keys working. */
                if (!inConsoleOrBind)
                {
                    int kbUp    = (g_sdlKeyboardState != NULL && (g_sdlKeyboardState[SDL_SCANCODE_W] || g_sdlKeyboardState[SDL_SCANCODE_UP]));
                    int kbDown  = (g_sdlKeyboardState != NULL && (g_sdlKeyboardState[SDL_SCANCODE_S] || g_sdlKeyboardState[SDL_SCANCODE_DOWN]));
                    int kbLeft  = (g_sdlKeyboardState != NULL && (g_sdlKeyboardState[SDL_SCANCODE_A] || g_sdlKeyboardState[SDL_SCANCODE_LEFT]));
                    int kbRight = (g_sdlKeyboardState != NULL && (g_sdlKeyboardState[SDL_SCANCODE_D] || g_sdlKeyboardState[SDL_SCANCODE_RIGHT]));

                    if (PsyX_RawControllerButtonHeld(SDL_CONTROLLER_BUTTON_DPAD_UP) && !kbUp)
                        cont->heldBtnFlags &= ~ControllerFlag_DpadUp;
                    if (PsyX_RawControllerButtonHeld(SDL_CONTROLLER_BUTTON_DPAD_DOWN) && !kbDown)
                        cont->heldBtnFlags &= ~ControllerFlag_DpadDown;
                    if (PsyX_RawControllerButtonHeld(SDL_CONTROLLER_BUTTON_DPAD_LEFT) && !kbLeft)
                        cont->heldBtnFlags &= ~ControllerFlag_DpadLeft;
                    if (PsyX_RawControllerButtonHeld(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) && !kbRight)
                        cont->heldBtnFlags &= ~ControllerFlag_DpadRight;
                }
            }
        }
#endif

        // TODO: Demagic hex values.
        ControllerData_AnalogToDigital(cont, (*(u16*)&cont->analogController.status & 0x5300) == 0x5300);

        // Directional held flag sanitation? TODO: Find out what it's doing.
        cont->heldBtnFlags = cont->heldBtnFlags | (((cont->heldBtnFlags << 20) | (cont->heldBtnFlags << 8)) &
                                                (ControllerFlag_LStickUp | ControllerFlag_LStickRight | ControllerFlag_LStickDown | ControllerFlag_LStickLeft));

        // Clear up/down held flags if concurrent.
        if ((cont->heldBtnFlags & (ControllerFlag_LStickUp | ControllerFlag_LStickDown)) == (ControllerFlag_LStickUp | ControllerFlag_LStickDown))
        {
            cont->heldBtnFlags &= ~(ControllerFlag_LStickUp | ControllerFlag_LStickDown);
        }

        // Clear left/right held flags if concurrent.
        if ((cont->heldBtnFlags & (ControllerFlag_LStickRight | ControllerFlag_LStickLeft)) == (ControllerFlag_LStickRight | ControllerFlag_LStickLeft))
        {
            cont->heldBtnFlags = cont->heldBtnFlags & ~(ControllerFlag_LStickRight | ControllerFlag_LStickLeft);
        }

        // Update clicked and released button flags.
        cont->clickedBtnFlags  = ~prevBtnsHeld & cont->heldBtnFlags;
        cont->releasedBtnFlags =  prevBtnsHeld & ~cont->heldBtnFlags;

        // Update pulse ticks.
        pulseTicks = cont->pulseTicks;
        if (cont->heldBtnFlags != prevBtnsHeld)
        {
            pulseTicks = 0;
        }
        else
        {
            pulseTicks += g_VBlanks;
        }

        // Update pulsed button flags.
        if (pulseTicks >= PULSE_INITIAL_INTERVAL_TICKS)
        {
            cont->pulsedBtnFlags = cont->heldBtnFlags;
            pulseTicks          = PULSE_INITIAL_INTERVAL_TICKS - PULSE_INTERVAL_TICKS;
        }
        else
        {
            cont->pulsedBtnFlags = cont->clickedBtnFlags;
        }

        btnsPulsed             = cont->pulsedBtnFlags;
        cont->pulseTicks     = pulseTicks;
        cont->pulsedGuiBtnFlags = btnsPulsed;

        // Clear left/right pulse flags if concurrent.
        if ((btnsPulsed & (ControllerFlag_LStickRight | ControllerFlag_LStickLeft)) == (ControllerFlag_LStickRight | ControllerFlag_LStickLeft))
        {
            cont->pulsedGuiBtnFlags &= ~(ControllerFlag_LStickRight | ControllerFlag_LStickLeft);
        }

        // Clear up/down pulse flags if concurrent.
        if ((cont->pulsedGuiBtnFlags & (ControllerFlag_LStickUp | ControllerFlag_LStickDown)) == (ControllerFlag_LStickUp | ControllerFlag_LStickDown))
        {
            cont->pulsedGuiBtnFlags &= ~(ControllerFlag_LStickUp | ControllerFlag_LStickDown);
        }

        // Clear left/right pulse flags if up/down is concurrent.
        if ((cont->pulsedGuiBtnFlags & (ControllerFlag_LStickUp | ControllerFlag_LStickDown)))
        {
            cont->pulsedGuiBtnFlags &= ~(ControllerFlag_LStickRight | ControllerFlag_LStickLeft);
        }
    }
}

void ControllerData_AnalogToDigital(s_ControllerData* cont, bool arg1) // 0x80034670
{
    s32 val;
    s32 axisIdx;
    s32 processedInputFlags;
    s32 normalizedAnalogData;
    s32 xorShiftedRawAnalog;
    s32 btnsHeld;
    s32 signedRawAnalog;
    s32 negativeDirBitIdx;
    s32 positiveDirBitIdx;

    btnsHeld = cont->heldBtnFlags;

    if (arg1)
    {
        signedRawAnalog     = *(u32*)&cont->analogController.rightX ^ 0x80808080;
        xorShiftedRawAnalog = signedRawAnalog;

        for (normalizedAnalogData = 0, axisIdx = 3;
             axisIdx >= 0;
             axisIdx--)
        {
            normalizedAnalogData <<= 8;
            val                    = xorShiftedRawAnalog >> 24;
            xorShiftedRawAnalog  <<= 8;

            if (val < -STICK_THRESHOLD)
            {
                normalizedAnalogData |= (val + STICK_THRESHOLD) & 0xFF;
                negativeDirBitIdx     = 23 - (axisIdx & (1 << 0));
                btnsHeld             |= 1 << (negativeDirBitIdx - (axisIdx * 2));
            }
            else if (val >= STICK_THRESHOLD)
            {
                normalizedAnalogData |= (val - (STICK_THRESHOLD - 1)) & 0xFF;
                positiveDirBitIdx     = (axisIdx & 0x1) + 21;
                btnsHeld             |= 1 << (positiveDirBitIdx - ((axisIdx >> 1) * 4));
            }
        }

        cont->heldBtnFlags = btnsHeld;
    }
    else
    {
        signedRawAnalog      = 0;
        normalizedAnalogData = 0;
    }

    processedInputFlags       = normalizedAnalogData;
    cont->sticks_20.rawData_0 = signedRawAnalog;

    // TODO: Demagic hex values. Analog stick or button flags?
    if (cont == g_Controller0)
    {
        if (!(processedInputFlags & 0xFF000000))
        {
            val = btnsHeld & 0x50;
            if (val == 0x40)
            {
                normalizedAnalogData = processedInputFlags | 0x2D000000;
            }
            else if (val == 0x10)
            {
                normalizedAnalogData = processedInputFlags | 0xD3000000;
            }
        }
        if (!(normalizedAnalogData & 0xFF0000))
        {
            val = btnsHeld & 0xA0;
            if (val == 0x20)
            {
                normalizedAnalogData |= 0x2D0000;
            }
            else if (val == 0x80)
            {
                normalizedAnalogData |= 0xD30000;
            }
        }
        if (!(processedInputFlags & 0xFF000000))
        {
            val = btnsHeld & 0x50;
            if (val == 0x40)
            {
                processedInputFlags |= 0x20000000;
            }
            else if (val == 0x10)
            {
                if (!(btnsHeld & g_GameWorkPtr->config.controllerConfig.run))
                {
                    processedInputFlags |= 0xE0000000;
                }
                else
                {
                    processedInputFlags |= 0xC0000000;
                }
            }
        }
        if (!(processedInputFlags & 0xFF0000))
        {
            val = btnsHeld & 0xA0;
            if (val == 0x20)
            {
                processedInputFlags |= 0x200000;
            }
            else if (val == 0x80)
            {
                processedInputFlags |= 0xE00000;
            }
        }
    }

    cont->sticks_24.rawData_0 = normalizedAnalogData;
    cont->field_28 = processedInputFlags;
}

bool func_8003483C(u16* arg0) // 0x8003483C
{
    if (g_Controller0->clickedBtnFlags & *(*arg0 + arg0))
    {
        *arg0 = *arg0 + 1;
    }
    else if (g_Controller0->clickedBtnFlags & (*(arg0 + 1)))
    {
        *arg0 = 2;
    }
    else if (g_Controller0->clickedBtnFlags & 0xFFFF)
    {
        *arg0 = 1;
    }

    if (*(*arg0 + arg0) == 0xFFFF)
    {
        *arg0 = 1;
        return true;
    }
    else
    {
        return false;
    }
}
