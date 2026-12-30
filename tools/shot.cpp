#ifdef _MSC_VER
#include <intrin.h>
#endif
#include <SDL_surface.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

extern "C" const std::uint32_t *juicebox_preview_home(int *width, int *height, int show_profile);

int main(int argc, char **argv)
{
    const char *output = argc > 1 ? argv[1] : "dist/preview_home.png";
    int width = 0, height = 0;
    const char *modes[] = {"home","profile","radio","lyrics","extras","reserved","quiz","unused","level","universe","party","result","chat","stress","radio_on","radio_off","radio_empty","radio_queue","radio_motion","radio_lyrics","radio_chat","favorites","chat_panel","chat_keys","settings","cup","cup_quiz","cards","cards_pack","cards_reveal","grid","grid_fx","grid_over","library","albums","album","tracker","charts","discover","search","downloads","opt_play","opt_look","opt_view","opt_data","opt_sys","nav","mini","radio_report","explore","dim","update_load","update","update_fail"};
    int mode = argc > 2 && !std::strcmp(argv[2], "stress") ? 13 : 0;
    if (argc > 2)
        for (int i = 0; i < int(sizeof(modes)/sizeof(modes[0])); ++i)
            if (!std::strcmp(argv[2], modes[i])) mode = i;
    const auto *pixels = juicebox_preview_home(&width, &height, mode);
    if (!pixels) return 1;
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 24, SDL_PIXELFORMAT_RGB24);
    if (!surface) return 1;
    int converted = SDL_ConvertPixels(width, height, SDL_PIXELFORMAT_ARGB8888, pixels, width * 4,
                                      SDL_PIXELFORMAT_RGB24, surface->pixels, surface->pitch);
    bool ok = converted == 0 &&
              stbi_write_png(output, width, height, 3, surface->pixels, surface->pitch);
    SDL_FreeSurface(surface);
    if (!ok) return 1;
    std::printf("[preview] %dx%d %s\n", width, height, output);
    return 0;
}
