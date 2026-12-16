#ifndef MD3_TOKENS_H
#define MD3_TOKENS_H

#include <stdint.h>

/* Sony Vita A8B8G8R8 packed pixel format (R in low byte, A in high byte) */
#define MD3_RGBA(r, g, b, a) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(r))

/* Dark Theme Color Roles ("Android Emerald", seed #3DDC84) */
#define MD3_DARK_SURFACE                   MD3_RGBA(14, 21, 17, 255)    /* #0E1511 */
#define MD3_DARK_SURFACE_DIM               MD3_RGBA(10, 16, 12, 255)    /* #0A100C */
#define MD3_DARK_SURFACE_BRIGHT            MD3_RGBA(51, 60, 54, 255)    /* #333C36 */
#define MD3_DARK_SURFACE_CONTAINER_LOWEST  MD3_RGBA(9, 15, 11, 255)     /* #090F0B */
#define MD3_DARK_SURFACE_CONTAINER_LOW     MD3_RGBA(20, 29, 23, 255)    /* #141D17 */
#define MD3_DARK_SURFACE_CONTAINER         MD3_RGBA(25, 35, 29, 255)    /* #19231D */
#define MD3_DARK_SURFACE_CONTAINER_HIGH    MD3_RGBA(34, 46, 39, 255)    /* #222E27 */
#define MD3_DARK_SURFACE_CONTAINER_HIGHEST MD3_RGBA(44, 57, 49, 255)    /* #2C3931 */

#define MD3_DARK_PRIMARY                   MD3_RGBA(61, 220, 132, 255)  /* #3DDC84 */
#define MD3_DARK_ON_PRIMARY                MD3_RGBA(0, 57, 28, 255)     /* #00391C */
#define MD3_DARK_PRIMARY_CONTAINER         MD3_RGBA(0, 82, 43, 255)     /* #00522B */
#define MD3_DARK_ON_PRIMARY_CONTAINER      MD3_RGBA(159, 248, 190, 255) /* #9FF8BE */

#define MD3_DARK_SECONDARY                 MD3_RGBA(180, 204, 185, 255) /* #B4CCB9 */
#define MD3_DARK_ON_SECONDARY              MD3_RGBA(32, 53, 39, 255)    /* #203527 */
#define MD3_DARK_SECONDARY_CONTAINER       MD3_RGBA(54, 75, 61, 255)    /* #364B3D */
#define MD3_DARK_ON_SECONDARY_CONTAINER    MD3_RGBA(208, 232, 213, 255) /* #D0E8D5 */

#define MD3_DARK_TERTIARY                  MD3_RGBA(136, 209, 230, 255) /* #88D1E6 */
#define MD3_DARK_ON_TERTIARY               MD3_RGBA(0, 54, 66, 255)     /* #003642 */
#define MD3_DARK_TERTIARY_CONTAINER        MD3_RGBA(0, 78, 95, 255)     /* #004E5F */
#define MD3_DARK_ON_TERTIARY_CONTAINER     MD3_RGBA(184, 234, 250, 255) /* #B8EAFA */

#define MD3_DARK_ERROR                     MD3_RGBA(255, 180, 171, 255) /* #FFB4AB */
#define MD3_DARK_ON_ERROR                  MD3_RGBA(105, 0, 5, 255)      /* #690005 */
#define MD3_DARK_ERROR_CONTAINER           MD3_RGBA(147, 0, 10, 255)    /* #93000A */
#define MD3_DARK_ON_ERROR_CONTAINER        MD3_RGBA(255, 218, 214, 255) /* #FFDAD6 */

#define MD3_DARK_WARNING                   MD3_RGBA(255, 208, 122, 255) /* #FFD07A */
#define MD3_DARK_ON_WARNING                MD3_RGBA(66, 44, 0, 255)     /* #422C00 */
#define MD3_DARK_WARNING_CONTAINER         MD3_RGBA(95, 65, 0, 255)     /* #5F4100 */
#define MD3_DARK_ON_WARNING_CONTAINER      MD3_RGBA(255, 222, 168, 255) /* #FFDEA8 */

#define MD3_DARK_ON_SURFACE                MD3_RGBA(224, 233, 226, 255) /* #E0E9E2 */
#define MD3_DARK_ON_SURFACE_VARIANT        MD3_RGBA(183, 197, 186, 255) /* #B7C5BA */
#define MD3_DARK_OUTLINE                   MD3_RGBA(130, 145, 134, 255) /* #829186 */
#define MD3_DARK_OUTLINE_VARIANT           MD3_RGBA(58, 71, 62, 255)    /* #3A473E */
#define MD3_DARK_SCRIM                     MD3_RGBA(0, 0, 0, 160)       /* #000000 @ 63% */

/* Light Theme Color Roles (for shared reference) */
#define MD3_LIGHT_SURFACE                   MD3_RGBA(245, 251, 246, 255) /* #F5FBF6 */
#define MD3_LIGHT_SURFACE_DIM               MD3_RGBA(214, 222, 216, 255) /* #D6DED8 */
#define MD3_LIGHT_SURFACE_BRIGHT            MD3_RGBA(245, 251, 246, 255) /* #F5FBF6 */
#define MD3_LIGHT_SURFACE_CONTAINER_LOWEST  MD3_RGBA(255, 255, 255, 255) /* #FFFFFF */
#define MD3_LIGHT_SURFACE_CONTAINER_LOW     MD3_RGBA(239, 245, 240, 255) /* #EFF5F0 */
#define MD3_LIGHT_SURFACE_CONTAINER         MD3_RGBA(233, 240, 234, 255) /* #E9F0EA */
#define MD3_LIGHT_SURFACE_CONTAINER_HIGH    MD3_RGBA(227, 234, 228, 255) /* #E3EAE4 */
#define MD3_LIGHT_SURFACE_CONTAINER_HIGHEST MD3_RGBA(221, 228, 222, 255) /* #DDE4DE */

#define MD3_LIGHT_PRIMARY                   MD3_RGBA(0, 109, 59, 255)    /* #006D3B */
#define MD3_LIGHT_ON_PRIMARY                MD3_RGBA(255, 255, 255, 255) /* #FFFFFF */
#define MD3_LIGHT_PRIMARY_CONTAINER         MD3_RGBA(159, 248, 190, 255) /* #9FF8BE */
#define MD3_LIGHT_ON_PRIMARY_CONTAINER      MD3_RGBA(0, 33, 14, 255)     /* #00210E */

#define MD3_LIGHT_SECONDARY                 MD3_RGBA(78, 99, 85, 255)    /* #4E6355 */
#define MD3_LIGHT_ON_SECONDARY              MD3_RGBA(255, 255, 255, 255) /* #FFFFFF */
#define MD3_LIGHT_SECONDARY_CONTAINER       MD3_RGBA(208, 232, 213, 255) /* #D0E8D5 */
#define MD3_LIGHT_ON_SECONDARY_CONTAINER    MD3_RGBA(12, 31, 19, 255)    /* #0C1F13 */

#define MD3_LIGHT_TERTIARY                  MD3_RGBA(16, 102, 124, 255)  /* #10667C */
#define MD3_LIGHT_ON_TERTIARY               MD3_RGBA(255, 255, 255, 255) /* #FFFFFF */
#define MD3_LIGHT_TERTIARY_CONTAINER        MD3_RGBA(184, 234, 250, 255) /* #B8EAFA */
#define MD3_LIGHT_ON_TERTIARY_CONTAINER     MD3_RGBA(0, 31, 40, 255)     /* #001F28 */

#define MD3_LIGHT_ERROR                     MD3_RGBA(186, 26, 26, 255)   /* #BA1A1A */
#define MD3_LIGHT_ON_ERROR                  MD3_RGBA(255, 255, 255, 255) /* #FFFFFF */
#define MD3_LIGHT_ERROR_CONTAINER           MD3_RGBA(255, 218, 214, 255) /* #FFDAD6 */
#define MD3_LIGHT_ON_ERROR_CONTAINER        MD3_RGBA(65, 0, 2, 255)      /* #410002 */

#define MD3_LIGHT_WARNING                   MD3_RGBA(125, 87, 0, 255)    /* #7D5700 */
#define MD3_LIGHT_ON_WARNING                MD3_RGBA(255, 255, 255, 255) /* #FFFFFF */
#define MD3_LIGHT_WARNING_CONTAINER         MD3_RGBA(255, 222, 168, 255) /* #FFDEA8 */
#define MD3_LIGHT_ON_WARNING_CONTAINER      MD3_RGBA(39, 25, 0, 255)     /* #271900 */

#define MD3_LIGHT_ON_SURFACE                MD3_RGBA(23, 29, 25, 255)    /* #171D19 */
#define MD3_LIGHT_ON_SURFACE_VARIANT        MD3_RGBA(64, 73, 67, 255)    /* #404943 */
#define MD3_LIGHT_OUTLINE                   MD3_RGBA(112, 121, 114, 255) /* #707972 */
#define MD3_LIGHT_OUTLINE_VARIANT           MD3_RGBA(192, 201, 194, 255) /* #C0C9C2 */
#define MD3_LIGHT_SCRIM                     MD3_RGBA(0, 0, 0, 128)       /* #000000 @ 50% */

/* Shape Radius Scale (pixels) */
#define MD3_RADIUS_XS   4
#define MD3_RADIUS_SM   8
#define MD3_RADIUS_MD   12
#define MD3_RADIUS_LG   16
#define MD3_RADIUS_XL   20
#define MD3_RADIUS_XXL  28

/* Spacing Grid (4px base) */
#define MD3_SPACE_1     4
#define MD3_SPACE_2     8
#define MD3_SPACE_3     12
#define MD3_SPACE_4     16
#define MD3_SPACE_5     20
#define MD3_SPACE_6     24
#define MD3_SPACE_8     32

#endif /* MD3_TOKENS_H */
