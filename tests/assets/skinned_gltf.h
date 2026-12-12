#pragma once

// A hand-built skinned glTF shared by the tests of the import, the import cache and the asset library: a quad
// (0,0,0) (1,0,0) (0,2,0) (1,2,0) skinned with the three joints root (0,0,0), upper (0,1,0) and tip (0,2,0), where
// upper -> helper -> tip and helper is no joint. The skin lists its joints child first (tip, root, upper), so the
// import reorders them, and its JOINTS_0 index that order:
//   vertex 0: root 1           vertex 1: root 0.5, upper 0.5
//   vertex 2: tip 1            vertex 3: tip 0.75, upper 0.25
// The buffer (made by a script; see the layout below) holds, at byte
//   0 the positions    48 WEIGHTS_0 (float)    112 the inverse bind matrices (tip, root, upper: translations by
//   minus each joint's bind position)    304 JOINTS_0 (unsigned byte)    320 the indices (unsigned short)
// Plain text, so it is included before `import std`.
inline constexpr const char* skinnedGltf = R"json({
  "asset": { "version": "2.0" },
  "buffers": [ { "byteLength": 332, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAEAAAAAAAACAPwAAAEAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAD8AAAA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAABAPwAAgD4AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAADAAAAAAAAAgD8AAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgL8AAAAAAACAPwEAAAABAgAAAAAAAAACAAAAAAEAAgACAAEAAwA=" } ],
  "bufferViews": [
    { "buffer": 0, "byteOffset": 0, "byteLength": 48 },
    { "buffer": 0, "byteOffset": 48, "byteLength": 64 },
    { "buffer": 0, "byteOffset": 112, "byteLength": 192 },
    { "buffer": 0, "byteOffset": 304, "byteLength": 16 },
    { "buffer": 0, "byteOffset": 320, "byteLength": 12 }
  ],
  "accessors": [
    { "bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, 0], "max": [1, 2, 0] },
    { "bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC4" },
    { "bufferView": 2, "componentType": 5126, "count": 3, "type": "MAT4" },
    { "bufferView": 3, "componentType": 5121, "count": 4, "type": "VEC4" },
    { "bufferView": 4, "componentType": 5123, "count": 6, "type": "SCALAR" }
  ],
  "meshes": [ { "name": "body", "primitives": [ { "attributes": { "POSITION": 0, "JOINTS_0": 3, "WEIGHTS_0": 1 }, "indices": 4 } ] } ],
  "skins": [ { "name": "rig", "inverseBindMatrices": 2, "joints": [3, 1, 2] } ],
  "nodes": [
    { "name": "mesh", "mesh": 0, "skin": 0 },
    { "name": "root", "children": [2] },
    { "name": "upper", "translation": [0, 1, 0], "children": [4] },
    { "name": "tip", "translation": [0, 1, 0], "rotation": [0, 0, 0.6, 0.8] },
    { "name": "helper", "children": [3] }
  ],
  "scenes": [ { "nodes": [0, 1] } ]
})json";
