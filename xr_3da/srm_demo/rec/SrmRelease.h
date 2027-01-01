#pragma once

// The keys of a release build (design F.5): the certificate and the
// key that signs the HEAD of every take, and the signature of a plug-in of the demo editor (SRMEditorPlugin.h). No
// engine header, no Windows header; nothing here throws. Main thread.
//
// THE INCLUDE FILE. intermediate/srm_demo_buildkey.inc (never in git) makes a build a release build. A tool outside
// this repository writes it. SrmRelease.cpp takes it in when it exists; without it the build is a developer build. The
// compiler does not notice that the file has come, gone or changed as long as nothing else did: compile SrmRelease.cpp
// again then, or build the solution anew. It is plain ASCII, C preprocessor lines only, and defines (every byte as
// 0x00 to 0xFF, separated by commas, one line each):
//
//     #define SRM_DEMO_HAS_RELEASE_KEY 1      absent (other files ask with #ifdef): a developer build, without the next five
//     #define SRM_DEMO_KEY_SHARE_0 0x..,...   32 bytes. Share 0 ^ share 1 ^ share 2 ^ share 3 is the private number d
//     #define SRM_DEMO_KEY_SHARE_1 0x..,...       of the release key (ECDSA P-256), big-endian. Shares 0 to 2 are
//     #define SRM_DEMO_KEY_SHARE_2 0x..,...       random bytes, made anew for every file
//     #define SRM_DEMO_KEY_SHARE_3 0x..,...
//     #define SRM_DEMO_RELEASE_PUBLIC 0x..,... 64 bytes: X, then Y of the release key, big-endian
//     #define SRM_DEMO_HAS_ROOT_KEY 1         absent: no root key
//     #define SRM_DEMO_ROOT_PUBLIC 0x..,...   64 bytes: X, then Y of the root key's public half
//     #define SRM_DROPIN_MIN_VERSION 1        the oldest version of a plug-in that is loaded; absent: 0
//
// srm_release.cert beside the exe is the certificate of F.5: at most 4096 bytes, lines "key=value" that end with \n
// alone, the first "release_key=" with the 128 hexadecimal digits of SRM_DEMO_RELEASE_PUBLIC, the last "root_sig=" with the
// root key's signature over all bytes in front of that line (crypto/SrmCertificate.h). It is made after linking.
//
// <plug-in without its extension>.sig beside a plug-in: two lines that end with \n alone, and nothing else:
//
//     version=<number, without zeros in front>
//     sig=<128 hexadecimal digits in small letters: r, then s in low-s form>
//
// the root key's signature over SHA256("srdm1/dropin" | u32 version, little-endian | all bytes of the plug-in).

namespace srmd {

enum EReleaseState
{
	RS_DEVELOPER,			// no release key in this build
	RS_RELEASE,				// WriterSetRelease was called: every take of this process is signed
	RS_RELEASE_NO_ROOT,		// the same, but this build has no root key, so nobody looked at the root key's signature in the certificate
	RS_NO_CERTIFICATE,		// it cannot be read
	RS_BAD_CERTIFICATE,		// not the text the HEAD can hold, or not signed by the root key
	RS_OTHER_CERTIFICATE,	// it names another release key
	RS_BAD_KEY				// the include file is wrong: the shares do not give the key of the public half
};

// Before WriterStart. folder: of the exe, without a backslash at its end. Only RS_RELEASE and RS_RELEASE_NO_ROOT leave a release key set.
EReleaseState ReleaseSetup(const wchar_t* folder);
bool DeveloperBuild();		// without a release key

enum EPluginState
{
	PS_GOOD,				// signed by the root key; or a developer build, which asks for no signature
	PS_NO_ROOT,				// a build with a release key and without a root key loads no plug-in
	PS_NO_SIGNATURE,		// no .sig file, or not the two lines
	PS_WRONG_SIGNATURE,
	PS_OLD,					// signed, with a version below SRM_DROPIN_MIN_VERSION
	PS_UNREADABLE			// or its real path cannot be told, or Windows would load another file by it
};

// file: a handle of the plug-in, opened for reading without write and delete sharing; it stays open as long as the plug-in is
// loaded. path gets the real path of that file, behind every link: load the plug-in by it. The handle holds the file and the
// folders of its real path, but not a link on the way that was used to open it. cap: characters of path.
EPluginState PluginCheck(void* file, wchar_t* path, size_t cap);

}	// namespace srmd
