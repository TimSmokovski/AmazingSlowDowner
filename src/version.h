// Version of the program and where updates come from.
// New version: raise both numbers here, build, publish the exe as a GitHub release with tag vX.Y.Z.
// Used by C++ and by res/app.rc, so ASCII only.
#pragma once

#define ASD_VERSION_STR "1.0.3"
#define ASD_VERSION_RC 1, 0, 3, 0

// GitHub repository "owner/name" whose releases carry AmazingSlowDowner.exe.
// Empty = updates are off. Only a repository that belongs to Tim may go here: whoever owns it
// decides which exe every copy of the player downloads.
#define ASD_REPO "TimSmokovski/AmazingSlowDowner"
