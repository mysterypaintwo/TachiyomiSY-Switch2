// SPDX-License-Identifier: Apache-2.0
// Shared between the Switch 2 platform files.
#pragma once

#include <string>

/// UDP log mirror: every log line is also broadcast on the LAN (port 6969)
/// and sent to each address in <data>/loghost.txt. Watch it with
/// scripts/log-listen.py. Never blocks the caller: lines are queued and a
/// worker thread sends them.
void netlogInit(const std::string& dataDir);
void netlogPump();
void netlogExit();
bool netlogActive();
