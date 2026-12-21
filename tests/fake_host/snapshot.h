/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#pragma once

/* Snapshot fixture format (data/schema/snapshot.schema.json): loader and writer for FakeHost. */

#include "fake_host/fake_host.h"

#include <string>

namespace fgp_test {

/** Replace FakeHost's screen, windows, elements, screen tag, conditions and profile with the
 *  snapshot's. Other state (queries, objects, recordings) is left alone. On failure returns
 *  false, sets *err to "<JSON path>: <problem>" and leaves the host unchanged. */
bool load_snapshot(FakeHost &host, const std::string &json, std::string *err);

/** Load a snapshot file from disk. */
bool load_snapshot_file(FakeHost &host, const std::string &path, std::string *err);

/** Serialise the host's current UI state in the snapshot format (pretty-printed). */
std::string write_snapshot(const FakeHost &host, const std::string &name);

} // namespace fgp_test
