#pragma once

// The hardware-test binary keeps its settings, account saves, save module and
// prepared copies separate even when a menu omits argv[0].
#ifdef IZ_BRERUN_TEST_INSTALL
#define IZ_INSTALL_FOLDER "nx2-brerun-test"
#else
#define IZ_INSTALL_FOLDER "nx2-brerun"
#endif

#define IZ2S_APP_ROOT "sdmc:/iz2s/modules/" IZ_INSTALL_FOLDER
#define KAIHEN_APP_ROOT "sdmc:/switch/" IZ_INSTALL_FOLDER
#define IZ_SHARED_DATA "sdmc:/" IZ_INSTALL_FOLDER
