// Clear Memory version - the single place to change it.
//
// Pushing a change to this file on the v2 branch makes GitHub Actions build both
// architectures, tag the commit (e.g. v2.0.1) and publish a release, as long as that
// version hasn't been released before. Keep the numbers and the string in step.
#pragma once

#define APP_VER_MAJOR  2
#define APP_VER_MINOR  0
#define APP_VER_PATCH  3
#define APP_VER_STRING "2.0.3"
