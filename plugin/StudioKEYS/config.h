/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) */
#define PLUG_NAME "StudioKEYS Micro Companion"
#define PLUG_MFR "LangitCinta! StageLabs"
#define PLUG_VERSION_HEX 0x0001010B
#define PLUG_VERSION_STR "1.1.11"
#define PLUG_UNIQUE_ID 'SkMi'
#define PLUG_MFR_ID 'StKy'
#define PLUG_URL_STR "https://studiokeys.local"
#define PLUG_EMAIL_STR "dev@langitcinta.local"
#define PLUG_COPYRIGHT_STR "Copyright 2026 LangitCinta! StageLabs"
#define PLUG_CLASS_NAME StudioKEYS

#define BUNDLE_NAME "StudioKEYS"
#define BUNDLE_MFR "LangitCintaStageLabs"
#define BUNDLE_DOMAIN "com"

#define PLUG_CHANNEL_IO "0-2"
#define SHARED_RESOURCES_SUBPATH "StudioKEYS"

#define PLUG_LATENCY 0
#define PLUG_TYPE 1
#define PLUG_DOES_MIDI_IN 1
#define PLUG_DOES_MIDI_OUT 1
#define PLUG_DOES_MPE 0
#define PLUG_DOES_STATE_CHUNKS 1
#define PLUG_HAS_UI 1
#define PLUG_WIDTH 1280
#define PLUG_HEIGHT 880
#define PLUG_FPS 60
#define PLUG_SHARED_RESOURCES 0
#define PLUG_HOST_RESIZE 0

#define AUV2_ENTRY StudioKEYS_Entry
#define AUV2_ENTRY_STR "StudioKEYS_Entry"
#define AUV2_FACTORY StudioKEYS_Factory
#define AUV2_VIEW_CLASS StudioKEYS_View
#define AUV2_VIEW_CLASS_STR "StudioKEYS_View"

#define AAX_TYPE_IDS 'SKM1', 'SKM2'
#define AAX_PLUG_MFR_STR "LcSl"
#define AAX_PLUG_NAME_STR "StudioKEYS Micro Companion\nSKMi"
#define AAX_DOES_AUDIOSUITE 0
#define AAX_PLUG_CATEGORY_STR "Synth"

#define VST3_SUBCATEGORY "Instrument|Synth"
#define CLAP_MANUAL_URL ""
#define CLAP_SUPPORT_URL ""
#define CLAP_DESCRIPTION "StudioKEYS Micro Companion — LangitCinta! StageLabs"
#define CLAP_FEATURES "instrument", "synthesizer"

#define APP_NUM_CHANNELS 2
#define APP_N_VECTOR_WAIT 0
#define APP_MULT 1
#define APP_COPY_AUV3 0
#define APP_SIGNAL_VECTOR_SIZE 64

#define PJS_FN "PlusJakartaSans-Regular.ttf"
#define PJS_MEDIUM_FN "PlusJakartaSans-Medium.ttf"
#define PJS_SEMIBOLD_FN "PlusJakartaSans-SemiBold.ttf"

#ifndef DEFAULT_FONT
#define DEFAULT_FONT "PlusJakartaSans-Regular"
#endif
