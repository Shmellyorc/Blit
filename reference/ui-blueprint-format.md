# Binary UI blueprint format

A version 1 `.ui` file describes one retained control tree. It can represent a menu, a HUD or a reusable component. It stores values, resource paths and direct reference indices. Code and event handlers belong in Blit source.

Run `blit ui check assets/ui/hud.ui` from the project root to validate the file and its nested blueprint dependencies. Use `--root PROJECT` to select a different project directory. The command takes a path relative to that directory. It reports a missing dependency with the path from the starting blueprint. For a cycle it reports the path through the cycle, including the repeated file. `blit build` applies the same checks to selected blueprint assets before packaging.

## File structure

The 20-byte header starts with the eight bytes `42 4c 49 54 55 49 00 00`. The next fields are the little-endian version (u16), flags (u16, zero for version 1), body length (u32) and CRC-32 of the body (u32, IEEE). The file ends at the declared body length. Fixed-width fields are little-endian. Variable unsigned integers use canonical unsigned LEB128, limited to 32 bits. Floating-point fields use finite IEEE 754 binary64. Indices are zero-based except for optional parent indices. The file can be compressed by the game asset pack.

The body contains these tables in order.

| Table | Records |
| --- | --- |
| Strings | Count followed by byte length and the UTF-8 bytes for each string, ordered by unsigned byte comparison and deduplicated. |
| Resources | Count followed by kind byte (image 0, font 1, theme 2), project-relative path string index and region flag. An image region uses four binary64 fields for x, y, width and height. |
| Ninepatches | Count followed by image resource index, four u16 source fields, four u16 border fields and one byte each for mode, edge fill and center fill. |
| Nodes and properties | Node count and total property count followed by the nodes in depth-first order. A node contains its control ID, relationship byte, encoded parent and property count. Its properties follow in ascending property ID order. |
| Exposed references | Count followed by reference name string index and node index, sorted by name. Names must be unique Blit identifiers of up to 128 bytes. |
| Nested components | Count followed by flattened component root index and source `.ui` path string index, sorted by root index. This table preserves the authoring relationship. The flattened nodes and properties contain the corresponding runtime data. |

Counts, string lengths, IDs and indices use unsigned LEB128 unless a fixed width is listed. The optional parent field stores zero for no parent and the parent index plus one otherwise. Relationship codes are child 0, tooltip 1 and collection item template 2. Nodes within templates can become separate instances. An exposed reference in the enclosing definition points to a concrete node.

Each node property stores its registry ID followed by the value in the registry's type. Strings, resources and ninepatches use indices into their tables. Booleans occupy one byte, integers and RGBA colors use four bytes, and enums use their unsigned ordinal. Vectors and rectangles contain two and four binary64 components. Choice lists contain a count followed by string indices. An item list contains a count followed by nonnegative signed 64-bit IDs, caption indices, encoded parent indices and a state byte whose low bits hold disabled and expanded. Captions are limited to 4,096 bytes. A TreeView item can refer to an earlier item as its parent.

The codec checks the file length, checksum, supported version, decoded storage, value types, property ranges, child policies and table references. It enforces the runtime tree depth limit, a 65,536-node limit and a 32 MiB file limit. Asset paths use forward slashes and project-relative components.
