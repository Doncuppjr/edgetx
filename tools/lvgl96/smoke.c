#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
void SDL_RenderPresent(SDL_Renderer* r)
{
  static int count;
  static unsigned start;
  if (!start) start = SDL_GetTicks();
  unsigned t = SDL_GetTicks() - start;
  static int keys[] = {SDLK_RETURN, SDLK_ESCAPE, SDLK_ESCAPE, SDLK_ESCAPE,
                       SDLK_s,      SDLK_ESCAPE, SDLK_m,      SDLK_ESCAPE};
  if (count < 16 && t >= 1200 + (count / 2) * 1400 + (count % 2) * 220) {
    SDL_Event e = {0};
    e.type = count % 2 ? SDL_KEYUP : SDL_KEYDOWN;
    e.key.keysym.sym = keys[count / 2];
    e.key.keysym.scancode = SDL_GetScancodeFromKey(e.key.keysym.sym);
    e.key.state = count % 2 ? SDL_RELEASED : SDL_PRESSED;
    SDL_PushEvent(&e);
    count++;
  }
  static int frame;
  if (t >= 900 + frame * 1400 && frame <= 8) {
    int w, h;
    SDL_GetRendererOutputSize(r, &w, &h);
    SDL_Surface* s =
        SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!SDL_RenderReadPixels(r, NULL, s->format->format, s->pixels,
                              s->pitch)) {
      char path[64];
      snprintf(path, 64, "screen%d.bmp", frame);
      SDL_SaveBMP(s, path);
    }
    SDL_FreeSurface(s);
    frame++;
  }
  if (t > 13000 && count == 16) {
    SDL_Event e = {0};
    e.type = SDL_QUIT;
    SDL_PushEvent(&e);
    count++;
  }
  ((void (*)(SDL_Renderer*))dlsym(RTLD_NEXT, "SDL_RenderPresent"))(r);
}
