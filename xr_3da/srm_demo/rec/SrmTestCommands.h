#pragma once

// The commands of the test scenarios that can hold back or change what goes into the encrypted part. They need -srm_test, and a
// build with a release key (SrmRelease.h) does not have them at all: neither code nor name. As everywhere, a change of the key file
// alone is not noticed by the compiler: a release is a clean build.
//
// A test names a file of its own.
#ifndef SRM_DEMO_BUILDKEY_FILE
#define SRM_DEMO_BUILDKEY_FILE "../../../intermediate/srm_demo_buildkey.inc"
#endif
#if __has_include(SRM_DEMO_BUILDKEY_FILE)
#include SRM_DEMO_BUILDKEY_FILE
#endif
// The file may say 0, too: that is a build without a release key.
#if defined(SRM_DEMO_HAS_RELEASE_KEY) && SRM_DEMO_HAS_RELEASE_KEY
#define SRMD_EVIDENCE_TESTS 0
#else
#define SRMD_EVIDENCE_TESTS 1
#define SRMD_TEST_SCAN "srm_demos_test_scan"
#define SRMD_TEST_STATE "srm_demos_test_state"
#endif
// The key itself is for SrmRelease.cpp alone.
#undef SRM_DEMO_KEY_SHARE_0
#undef SRM_DEMO_KEY_SHARE_1
#undef SRM_DEMO_KEY_SHARE_2
#undef SRM_DEMO_KEY_SHARE_3
