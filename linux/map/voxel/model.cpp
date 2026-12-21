// SPDX-License-Identifier: GPL-3.0-or-later
#include "model.h"
#include "model_colors.h"
#include <cstring>
#include "always.h"
#include "rect.h"
#include "_surface.h"
#include "_voxel.h"
#include "abuffer.h"
#include "ccfile.h"
#include "convert.h"
#include "draw.h"
#include "dsurface.h"
#include "palette.h"
#include "zbuffer.h"

namespace ra2::voxel {
namespace {
// Render() uses shared 8-bit scratch surfaces, normal and light tables.
// Restore the active game's settings after each complete draw.
struct DrawState {
    Lookup table;
    unsigned char normals[VOXEL_PALETTE_SIZE];
    BOOL lighting = VoxelDrawSystem::EnableLighting;
    BOOL depth = VoxelDrawSystem::EnableZBuffer;
    ABuffer* alpha = AlphaBuffer;
    ZBuffer* z = DepthBuffer;
    DrawState(const Pose& pose, const Lookup& colors)
    {
        std::memcpy(table, VoxelPaletteTranslateTable, sizeof(table));
        std::memcpy(VoxelPaletteTranslateTable, colors, sizeof(table));
        std::memcpy(normals, VoxelNormalTranslateTable, sizeof(normals));
        Init_Normal_Lookup();
        VoxelDrawSystem::EnableLighting = pose.lighting;
        VoxelDrawSystem::EnableZBuffer = pose.depth;
        AlphaBuffer = nullptr;
        DepthBuffer = nullptr;
    }
    ~DrawState()
    {
        VoxelDrawSystem::Reset();
        VoxelDrawSystem::EnableLighting = lighting;
        VoxelDrawSystem::EnableZBuffer = depth;
        std::memcpy(VoxelNormalTranslateTable, normals, sizeof(normals));
        std::memcpy(VoxelPaletteTranslateTable, table, sizeof(table));
        AlphaBuffer = alpha;
        DepthBuffer = z;
    }
};
} // namespace

struct Model::Impl {
    VoxelLibrary voxels;
    MotionLibrary motion;
    PaletteClass palette;
    Lookup lookup{};
    std::unique_ptr<ConvertClass> converter;

    bool load(const char* vxl, const char* hva, const char* vpl, const char* unit_palette)
    {
        if (!vxl || !*vxl) return false;
        CCFileClass geometry(vxl);
        if (!geometry.Is_Available() || !voxels.Read_File(geometry)) return false;
        if (hva) {
            CCFileClass animation(hva);
            if (!animation.Is_Available() || !motion.Read_File(animation) ||
                unsigned(motion.Get_Layer_Count()) != voxels.Get_Layer_Count()) return false;
            motion.Scale(voxels.Get_Layer_Info(0,0).Scale);
        }

        return load_colors(geometry, vpl, unit_palette, palette, lookup);
    }

    bool draw(Surface& target, int x, int y, const Rect& clip, const Pose& pose)
    {
        if (!VisibleSurface || target.Bytes_Per_Pixel() != 2 ||
            DSurface::Get_Primary_Color_Mode() != COLORMODE_565) return false;
        if (pose.drawer && pose.drawer->Bytes_Per_Pixel() != target.Bytes_Per_Pixel()) return false;
        if (!pose.drawer && !converter) converter = std::make_unique<ConvertClass>(palette,palette,*VisibleSurface);
        auto* colors = pose.drawer ? pose.drawer : converter.get();

        DrawState state(pose,lookup);
        Matrix3D camera(true), light_rotation(true), facing(true);
        camera.Rotate_X(-DefaultCameraAngle);
        light_rotation.Rotate_Y(DefaultLightAngle);
        const auto light = light_rotation * Vector3(-0.707106f,-0.707106f,0);
        facing.Rotate_Z(DirType(Dir32(pose.facing % 32)).As_Radian32());
        if (pose.forward) facing.Translate_X(pose.forward);

        auto render = [&](bool shadow) {
            VoxelDrawSystem::Reset();
            if (!shadow)
                VoxelDrawSystem::Precalculate_Light(&voxels,0,0,facing,camera,light,3.f);
            for (unsigned i = 0; i < voxels.Get_Layer_Count(); ++i) {
                auto transform = motion.Get_Frame_Count()
                    ? facing * motion.Get_Layer_Matrix(i,pose.frame) : facing;
                if (shadow) {
                    VoxelDrawSystem::Prep_For_Shadow(&voxels,i,0,camera,transform,
                                                      Vector3(-6*light.X,0,0),nullptr,0,0);
                } else {
                    VoxelDrawSystem::Prep_For_Object(&voxels,i,0,camera * transform);
                }
            }
            auto region = VoxelDrawSystem::Render();
            if (region.Bounds.Width <= 0 || region.Bounds.Height <= 0) return false;
            auto* remap = !shadow && pose.remap ? pose.remap->data() : nullptr;
            auto* blitter = shadow ? colors->Blitter_From_Flags(SHAPE_DARKEN) : nullptr;
            Blit_Block(target,*colors,*VoxelDrawSystem::Get_Surface(),region.Bounds,
                       region.Point + Point2D(x-clip.X,y-clip.Y),clip,remap,blitter);
            colors->Set_Remap(nullptr);
            return true;
        };
        return (!pose.shadow || render(true)) && render(false);
    }
};

Model::Model(const char* vxl, const char* hva, const char* vpl, const char* palette)
    : impl(std::make_unique<Impl>())
{
    if (!impl->load(vxl,hva,vpl,palette)) impl.reset();
}
Model::~Model() = default;
bool Model::valid() const { return bool(impl); }
unsigned Model::frames() const
{
    if (!impl) return 0;
    return impl->motion.Get_Frame_Count() ? impl->motion.Get_Frame_Count() : 1;
}
unsigned Model::layers() const { return impl ? impl->voxels.Get_Layer_Count() : 0; }
bool Model::draw(Surface& target, int x, int y, const Pose& pose)
{
    return impl && impl->draw(target,x,y,target.Get_Rect(),pose);
}
bool Model::draw_clipped(Surface& target, int x, int y, int left, int top,
                         int width, int height, const Pose& pose)
{
    if (!impl || left < 0 || top < 0 || width < 1 || height < 1 ||
        width > target.Get_Width() - left || height > target.Get_Height() - top) return false;
    return impl->draw(target,x,y,Rect(left,top,width,height),pose);
}
} // namespace ra2::voxel
