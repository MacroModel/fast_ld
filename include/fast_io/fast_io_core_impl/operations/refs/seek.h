#pragma once

/*
 * Seek and buffer-flush capability probes (CPO level).
 *
 * Directional and bidirectional observers may expose element-based or
 * byte-based seek operations plus explicit buffer-flush commands. The 15
 * canonical `has_*_stream_{buffer_flush,seek,seek_bytes}_define` concepts in
 * `fast_io::operations::decay::defines` are defined in `concepts/region_io.h`
 * so both Layer-0 device-lattice concepts (`seekable_stream_*_device`,
 * `stream_*_device` `(seek + P)` synthesis) and Layer-1 `operations::*` share
 * identical C++20 atomic constraint identities (`[temp.constr.atomic]`).
 */
