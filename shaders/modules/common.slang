module common;

import modules.bindless;

// Data the C++ side writes, mirrored member for member (scalar layout; see shaders/modules/README.md).

namespace common
{
    /// render_passes::InstanceFlags bits, in indirectDraw::Instance::flags and the CPU-driven push constants' flags.
    public static const uint INSTANCE_MIRRORED = 1 << 0; // Negative determinant: triangles wind the other way
    public static const uint INSTANCE_SKINNED = 1 << 1;  // Deformed by GPU skinning: culled by its pose bounds, not by meshlet

    public struct Frustum
    {
        public float4 planes[6]; // render_graph::Frustum
    }

    /// render_passes::CameraData, written by the scene update pass once per frame. Rasterization uses the jittered
    /// matrices; everything else (culling, reprojection, lighting) the unjittered ones.
    public struct Camera
    {
        public float4x4 view;
        public float4x4 projection;
        public float4x4 viewProjection;
        public float4x4 jitteredProjection;        // projection moved by jitter
        public float4x4 jitteredViewProjection;    // viewProjection moved by jitter
        public float4x4 previousViewProjection;    // Last frame's unjittered; this frame's after a camera cut
        public float4x4 inverseJitteredProjection; // jitteredProjection inverted: "Depth" to view space (modules/depth.slang)
        public Frustum frustum;                    // Of the unjittered viewProjection
        public float3 position;
        public float2 jitter; // This frame's sub-pixel offset in normalized device coordinates; zero when not jittering

        /// An orthographic projection (a directional light's shadow view) has (0, 0, 0, 1) as its last row.
        public property bool isOrthographic
        {
            get { return projection[3][3] == 1.0; }
        }

        /// The direction the camera looks along in world space: its view's -Z.
        public property float3 forward
        {
            get { return -view[2].xyz; }
        }
    }

    /// assets::Vertex
    public struct Vertex
    {
        public float3 position;
        public float3 normal;
        public float2 uv;
        public float3 color;
        public float4 tangent; // xyz the tangent, w the bitangent sign (±1): bitangent = cross(normal, tangent.xyz) * w
    }

    /// assets::SkinWeights: the four joints that move a vertex of a skinned mesh and their weights, as unorm16
    /// (65535 is 1). Each pair of 16-bit values is one uint, the lower half first, so no 16-bit storage is needed.
    public struct SkinWeights
    {
        uint2 packedJoints;
        uint2 packedWeights;

        /// The index into the skeleton's joints (the palette) of slot 'slot', 0 to 3.
        public func joint(uint slot) -> uint
        {
            return unpack16(packedJoints[slot >> 1], slot);
        }

        /// The weight of slot 'slot', 0 to 1.
        public func weight(uint slot) -> float
        {
            return float(unpack16(packedWeights[slot >> 1], slot)) / 65535.0;
        }

        static func unpack16(uint word, uint slot) -> uint
        {
            return (slot & 1) == 0 ? word & 0xffff : word >> 16;
        }
    }

    /// assets::BoundingSphere
    public struct BoundingSphere
    {
        public float3 center;
        public float radius;

        /// The radius grows by an upper bound of the matrix's largest scale, exact without shear: the twin of
        /// math::maxScale, from the matrix's columns (mat[i] is row i).
        public func transform(float4x4 mat) -> BoundingSphere
        {
            let x = float3(mat[0][0], mat[1][0], mat[2][0]);
            let y = float3(mat[0][1], mat[1][1], mat[2][1]);
            let z = float3(mat[0][2], mat[1][2], mat[2][2]);
            let xy = abs(dot(x, y));
            let xz = abs(dot(x, z));
            let yz = abs(dot(y, z));
            let maxScale = sqrt(max(dot(x, x) + xy + xz, max(dot(y, y) + xy + yz, dot(z, z) + xz + yz)));
            return BoundingSphere(mul(mat, float4(center, 1.0)).xyz, radius * maxScale);
        }
    }

    public struct NormalCone
    {
        public int8_t axis_s8[3];
        public int8_t cutoff_s8;

        public property float3 axis
        {
            get { return float3(axis_s8[0], axis_s8[1], axis_s8[2]) / 127.0; }
        }

        public property float cutoff
        {
            get { return float(cutoff_s8) / 127.0; }
        }
    }

    /// assets::Meshlet
    public struct Meshlet
    {
        public BoundingSphere bounds;
        public NormalCone cone;
        public uint vertexOffset;
        public uint primitiveOffset;
        public uint8_t vertexCount;
        public uint8_t primitiveCount;
    }

    /// assets::StaticMesh::GpuData: a whole mesh, reached through one address.
    /// Struct pointers are stored as plain addresses and exposed as properties: slangc 2025.17
    /// (Vulkan SDK 1.4.328) emits a duplicate OpTypeForwardPointer for a struct pointer member of a
    /// struct that is itself reached through a pointer, which spirv-val rejects.
    public struct Mesh
    {
        uint64_t vertexAddress; // Vertex*
        public uint* indices;
        uint64_t meshletAddress; // Meshlet*
        public uint* meshletVertices;
        public uint8_t* meshletPrimitives;
        public uint vertexCount;
        public uint indexCount;
        public uint meshletCount;
        public BoundingSphere bounds;

        public property Vertex* vertices
        {
            get { return (Vertex*)vertexAddress; }
        }

        public property Meshlet* meshlets
        {
            get { return (Meshlet*)meshletAddress; }
        }
    }

    /// A skinned instance's mesh block (render_passes::detail::SkinnedMeshGpuData; INSTANCE_SKINNED): its Mesh, whose
    /// vertices are this frame's skinned ones, then last frame's.
    public struct SkinnedMesh
    {
        public Mesh mesh;
        uint64_t previousVertexAddress; // Vertex*

        public property Vertex* previousVertices
        {
            get { return (Vertex*)previousVertexAddress; }
        }
    }

    /// Where vertex 'index' of an instance's mesh was last frame, in model space: a skinned instance's (INSTANCE_SKINNED
    /// in 'flags') in last frame's skinned vertices, which hold this frame's when it has no previous pose; any other's
    /// where it is now. The instance's previous model matrix places it in last frame's world.
    public func previousPosition(Mesh* mesh, uint flags, uint index) -> float3
    {
        if ((flags & INSTANCE_SKINNED) != 0)
            return ((SkinnedMesh*)mesh)->previousVertices[index].position;
        return mesh->vertices[index].position;
    }

    public struct GBuffer
    {
        [vk::location(0)] public float4 normal;
        [vk::location(1)] public float4 albedo;
        [vk::location(2)] public float4 arm;
        [vk::location(3)] public float4 emissive;
        [vk::location(4)] public float2 motion; // motionVector
    }

    /// How far a point moved on screen since the last frame, in uv (0 to 1 across the view, y down), from its
    /// unjittered clip position this frame (Camera::viewProjection) and last frame (Camera::previousViewProjection,
    /// with the instance's previous model). Sampling last frame's image at uv - motion finds the point there.
    /// render_passes::detail::motionVector is its C++ twin.
    public func motionVector(float4 currentClip, float4 previousClip) -> float2
    {
        // Normalized device coordinates span 2 across the view, uv 1; both have y down (the projection flips it).
        return (currentClip.xy / currentClip.w - previousClip.xy / previousClip.w) * 0.5;
    }
}
