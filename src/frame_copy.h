#pragma once

// Copy a finished Full HD scene into a padded or scaled output buffer.
static void copy_frame(unsigned char *output, size_t stride, int width, int height, const uint32_t *scene,
                       const uint16_t *screen_x, const Cover *brand) {
    for (int y = 0; y < height; ++y) {
        uint32_t *line = (uint32_t *)(output + (size_t)y * stride);
        const uint32_t *input = scene + (y * HEIGHT / height) * WIDTH;
        if (width == WIDTH) memcpy(line, input, WIDTH * sizeof(*line));
        else for (int x = 0; x < width; ++x) line[x] = input[screen_x[x]];
    }
    if (width != WIDTH && brand && brand->pixels) {
        const int x = (BRAND_X * width + WIDTH - 1) / WIDTH;
        const int y = (BRAND_Y * height + HEIGHT - 1) / HEIGHT;
        const size_t row_bytes = (size_t)brand->width * 4;
        for (int row = 0; row < brand->height; ++row)
            memcpy(output + (size_t)(y + row) * stride + x * 4,
                   brand->pixels + (size_t)row * row_bytes, row_bytes);
    }
}
