// When the server runs, and what the handlers may ask it.
#pragma once

#include <stdbool.h>

// The server is being stopped: a transfer gives up now. From any task.
bool aka_web_server_stopping(void);
// A file starts or stops moving to or from the card. Server task only.
void aka_web_server_set_transferring(bool on);
// Whether one moves now. From any task.
bool aka_web_transferring(void);
// An upload, once admitted, may take as long as it needs. Server task only.
void aka_web_server_long_body(void);

// Files were added, moved or removed: the music library looks again once it has
// been quiet for a while. From any task.
void aka_web_server_files_changed(void);
