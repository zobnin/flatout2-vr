cmake_minimum_required(VERSION 3.22)
project(flatout2_quest LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(work ${root}/work)
set(rt ${root}/runtime)
set(dx ${rt}/sdk/include/dxvk/native)
set(mojo ${root}/third_party/mojoshader)
set(recomp ${work}/nfsu2/ports/r36s/sdk/include/recomp32)
set(glue ${ANDROID_NDK}/sources/android/native_app_glue)
set(loader ${work}/openxr/prefab/modules)
add_library(openxr_loader SHARED IMPORTED)
set_target_properties(openxr_loader PROPERTIES IMPORTED_LOCATION
    ${loader}/openxr_loader/libs/android.arm64-v8a/libopenxr_loader.so)
add_compile_options(-O2 -fno-strict-aliasing -ffp-contract=off -fvisibility=hidden)
add_compile_definitions(NFS_FIXED_GUEST_BASE=0x1000000000ULL RECOMP_TLS=__thread
    RECOMP_TLS_STRUCT RECOMP_STRICT_ICALL RECOMP_X87_WINDOW)
include_directories(${recomp})
add_library(port OBJECT
    ${rt}/guest/guest_runtime.cpp ${rt}/guest/d3d9_bridge.cpp
    ${rt}/native/port_native.c ${rt}/native/fo2_video.c
    ${rt}/d3d9_gles/d3d9_gles.cpp
    ${mojo}/mojoshader.c ${mojo}/mojoshader_common.c
    ${mojo}/profiles/mojoshader_profile_common.c ${mojo}/profiles/mojoshader_profile_glsl.c)
target_compile_definitions(port PRIVATE FO2_QUEST NFS_PARALLEL_GUEST NFS_R36S NFS_GLES
    NFS_D3D9_BACKEND FO2_D3DX_LIFTED NDEBUG
    SUPPORT_PROFILE_ARB1=0 SUPPORT_PROFILE_ARB1_NV=0 SUPPORT_PROFILE_HLSL=0
    SUPPORT_PROFILE_METAL=0 SUPPORT_PROFILE_D3D=0 SUPPORT_PROFILE_BYTECODE=0
    SUPPORT_PROFILE_SPIRV=0 SUPPORT_PROFILE_GLSPIRV=0
    MOJOSHADER_DEPTH_CLIPPING MOJOSHADER_FLIP_RENDERTARGET)
target_include_directories(port PRIVATE native ${loader}/headers/include ${rt}/guest ${work}/gen ${rt}/native ${rt}/d3d9_gles
    ${rt}/sdk/include/win32hle ${rt}/sdk/include/dxvk ${mojo})
target_include_directories(port SYSTEM PRIVATE ${dx} ${dx}/windows ${dx}/directx)
file(GLOB generated CONFIGURE_DEPENDS "${work}/gen/*recomp_*.c")
if(NOT EXISTS "${work}/gen/fo2_exe_profile.h" OR NOT EXISTS "${work}/gen/fo2_text_tables.h"
   OR NOT EXISTS "${work}/gen/nfs_lw.h" OR NOT EXISTS "${work}/gen/recomp_dispatch.c"
   OR NOT EXISTS "${work}/gen/d3dx_recomp_dispatch.c" OR NOT EXISTS "${recomp}/recomp_types.h")
    message(FATAL_ERROR "Missing local game build. See quest/README.md for prepare.sh and lift.py.")
endif()
add_library(guest OBJECT ${generated})
target_compile_definitions(guest PRIVATE RECOMP_LOCAL_REGS RECOMP_MEM_QUAL=
    NFS_X87_LOCAL NFS_X87_LW)
target_include_directories(guest PRIVATE ${work}/gen)
target_compile_options(guest PRIVATE -include ${rt}/guest/arm64_guest.h -fexceptions
    -fwrapv -fno-math-errno -w -g0 -O1)
add_library(flatout2 SHARED native/main.cpp native/xr.cpp ${glue}/android_native_app_glue.c)
target_compile_definitions(flatout2 PRIVATE FO2_QUEST)
if(FO2_RACE_TEST)
    target_compile_definitions(port PRIVATE FO2_RACE_TEST)
    target_compile_definitions(flatout2 PRIVATE FO2_RACE_TEST)
    target_compile_options(flatout2 PRIVATE -UNDEBUG) # FrameTrace CSV
endif()
target_include_directories(flatout2 PRIVATE native ${rt}/guest ${rt}/d3d9_gles
    ${glue} ${loader}/headers/include)
target_link_libraries(flatout2 PRIVATE port guest openxr_loader android aaudio log GLESv3 EGL)
