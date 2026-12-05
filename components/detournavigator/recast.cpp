#include "recast.hpp"

#include <algorithm>
#include <new>

#include <Recast.h>
#include <RecastAlloc.h>

namespace DetourNavigator
{
    void* permRecastAlloc(std::size_t size)
    {
        void* const result = rcAlloc(size, RC_ALLOC_PERM);
        if (result == nullptr)
            throw std::bad_alloc();
        return result;
    }

    void permRecastAlloc(rcPolyMesh& value)
    {
        permRecastAlloc(value.verts, getVertsLength(value));
        permRecastAlloc(value.polys, getPolysLength(value));
        permRecastAlloc(value.regs, getRegsLength(value));
        permRecastAlloc(value.flags, getFlagsLength(value));
        permRecastAlloc(value.areas, getAreasLength(value));
    }

    void permRecastAlloc(rcPolyMeshDetail& value)
    {
        try
        {
            permRecastAlloc(value.meshes, getMeshesLength(value));
            permRecastAlloc(value.verts, getVertsLength(value));
            permRecastAlloc(value.tris, getTrisLength(value));
        }
        catch (...)
        {
            freePolyMeshDetail(value);
            throw;
        }
    }

    void freePolyMeshDetail(rcPolyMeshDetail& value) noexcept
    {
        rcFree(value.meshes);
        value.meshes = nullptr;
        rcFree(value.verts);
        value.verts = nullptr;
        rcFree(value.tris);
        value.tris = nullptr;
    }

    void copyPolyMesh(const rcPolyMesh& src, rcPolyMesh& dst)
    {
        dst.nverts = src.nverts;
        dst.npolys = src.npolys;
        dst.maxpolys = src.maxpolys;
        dst.nvp = src.nvp;
        rcVcopy(dst.bmin, src.bmin);
        rcVcopy(dst.bmax, src.bmax);
        dst.cs = src.cs;
        dst.ch = src.ch;
        dst.borderSize = src.borderSize;
        dst.maxEdgeError = src.maxEdgeError;
        permRecastAlloc(dst);
        // **By `std::copy_n`, which copies nothing from no array**: a tile with no mesh has none (`isEmpty`), and
        // `memcpy` is undefined on a null pointer even for no bytes.
        std::copy_n(src.verts, getVertsLength(src), dst.verts);
        std::copy_n(src.polys, getPolysLength(src), dst.polys);
        std::copy_n(src.regs, getRegsLength(src), dst.regs);
        std::copy_n(src.flags, getFlagsLength(src), dst.flags);
        std::copy_n(src.areas, getAreasLength(src), dst.areas);
    }

    void copyPolyMeshDetail(const rcPolyMeshDetail& src, rcPolyMeshDetail& dst)
    {
        dst.nmeshes = src.nmeshes;
        dst.nverts = src.nverts;
        dst.ntris = src.ntris;
        permRecastAlloc(dst);
        std::copy_n(src.meshes, getMeshesLength(src), dst.meshes);
        std::copy_n(src.verts, getVertsLength(src), dst.verts);
        std::copy_n(src.tris, getTrisLength(src), dst.tris);
    }
}
