#pragma once

// The skinned glTF of skinned_gltf.h with animations, shared by the tests of the import, the import cache and the asset
// library. A second buffer holds the keys, and a node "outside" (5) is not in the scene. Made by a script from
// skinned_gltf.h. Animation "walk" (duration 2):
//   channel 0: tip rotation, STEP, times 0 1, identity then (0, 0, 0.6, 0.8)
//   channel 1: upper translation, LINEAR, times 0 0.5 2, (0, 1, 0) (0, 1.5, 0) (0, 1, 0)
//   channel 2: root scale, CUBICSPLINE, times 0 1, (in, value, out) (0, 0, 0) (1, 1, 1) (1, 0, 0), (0, 1, 0) (2, 2, 2) (0, 0, 0)
//   channels 3 and 4: morph-target weights of node "mesh", left out with one warning
//   channel 5: node "outside", left out with a warning
// The second animation has no name: upper rotation, LINEAR, times 0 0.5 2, identity, (0, 0.6, 0, 0.8), identity.
// Plain text, so it is included before `import std`.
inline constexpr const char* animatedGltf = R"json({
  "asset": {"version": "2.0"},
  "buffers": [
    {"byteLength": 332, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAEAAAAAAAACAPwAAAEAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAD8AAAA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAABAPwAAgD4AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAADAAAAAAAAAgD8AAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgL8AAAAAAACAPwEAAAABAgAAAAAAAAACAAAAAAEAAgACAAEAAwA="},
    {"byteLength": 216, "uri": "data:application/octet-stream;base64,AAAAAAAAgD8AAAAAAAAAPwAAAEAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAACamRk/zcxMPwAAAAAAAIA/AAAAAAAAAAAAAMA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAIA/AACAPwAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAEAAAABAAAAAQAAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAACamRk/AAAAAM3MTD8AAAAAAAAAAAAAAAAAAIA/"}
  ],
  "bufferViews": [
    {"buffer": 0, "byteOffset": 0, "byteLength": 48},
    {"buffer": 0, "byteOffset": 48, "byteLength": 64},
    {"buffer": 0, "byteOffset": 112, "byteLength": 192},
    {"buffer": 0, "byteOffset": 304, "byteLength": 16},
    {"buffer": 0, "byteOffset": 320, "byteLength": 12},
    {"buffer": 1, "byteOffset": 0, "byteLength": 8},
    {"buffer": 1, "byteOffset": 8, "byteLength": 12},
    {"buffer": 1, "byteOffset": 20, "byteLength": 32},
    {"buffer": 1, "byteOffset": 52, "byteLength": 36},
    {"buffer": 1, "byteOffset": 88, "byteLength": 72},
    {"buffer": 1, "byteOffset": 160, "byteLength": 8},
    {"buffer": 1, "byteOffset": 168, "byteLength": 48}
  ],
  "accessors": [
    {"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, 0], "max": [1, 2, 0]},
    {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC4"},
    {"bufferView": 2, "componentType": 5126, "count": 3, "type": "MAT4"},
    {"bufferView": 3, "componentType": 5121, "count": 4, "type": "VEC4"},
    {"bufferView": 4, "componentType": 5123, "count": 6, "type": "SCALAR"},
    {"bufferView": 5, "componentType": 5126, "count": 2, "type": "SCALAR", "min": [0], "max": [1]},
    {"bufferView": 6, "componentType": 5126, "count": 3, "type": "SCALAR", "min": [0], "max": [2]},
    {"bufferView": 7, "componentType": 5126, "count": 2, "type": "VEC4"},
    {"bufferView": 8, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 9, "componentType": 5126, "count": 6, "type": "VEC3"},
    {"bufferView": 10, "componentType": 5126, "count": 2, "type": "SCALAR"},
    {"bufferView": 11, "componentType": 5126, "count": 3, "type": "VEC4"}
  ],
  "meshes": [{"name": "body", "primitives": [{"attributes": {"POSITION": 0, "JOINTS_0": 3, "WEIGHTS_0": 1}, "indices": 4}]}],
  "skins": [{"name": "rig", "inverseBindMatrices": 2, "joints": [3, 1, 2]}],
  "nodes": [
    {"name": "mesh", "mesh": 0, "skin": 0},
    {"name": "root", "children": [2]},
    {"name": "upper", "translation": [0, 1, 0], "children": [4]},
    {"name": "tip", "translation": [0, 1, 0], "rotation": [0, 0, 0.6, 0.8]},
    {"name": "helper", "children": [3]},
    {"name": "outside", "translation": [5, 0, 0]}
  ],
  "animations": [
    {"name": "walk",
      "samplers": [
        {"input": 5, "output": 7, "interpolation": "STEP"},
        {"input": 6, "output": 8, "interpolation": "LINEAR"},
        {"input": 5, "output": 9, "interpolation": "CUBICSPLINE"},
        {"input": 5, "output": 10, "interpolation": "LINEAR"}
      ],
      "channels": [
        {"sampler": 0, "target": {"node": 3, "path": "rotation"}},
        {"sampler": 1, "target": {"node": 2, "path": "translation"}},
        {"sampler": 2, "target": {"node": 1, "path": "scale"}},
        {"sampler": 3, "target": {"node": 0, "path": "weights"}},
        {"sampler": 3, "target": {"node": 0, "path": "weights"}},
        {"sampler": 1, "target": {"node": 5, "path": "translation"}}
      ]
    },
    {
      "samplers": [
        {"input": 6, "output": 11}
      ],
      "channels": [
        {"sampler": 0, "target": {"node": 2, "path": "rotation"}}
      ]
    }
  ],
  "scenes": [{"nodes": [0, 1]}]
})json";
