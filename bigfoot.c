#ifdef _WIN32
#include <windows.h>
#endif
#include <GLFW/glfw3.h>
#include <GL/glext.h>
#include <GL/glu.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <jpeglib.h>

#define TEX_SIZE 128
#define BEAM_ANGLE 24
#define CLUE_PROPS 6
#define PROP_SIDES 10
#define PI 3.14159265358979323846
#define REACH_DISTANCE 1.25f
#define COVER_HOLD 6.0f
#define COVER_STEP 2.1f

typedef struct
{
    float x, y, z;
} Vec;
typedef struct
{
    float x, z, radius, height;
    int tree;
} Prop;
typedef struct
{
    Vec corner[4];
    Vec normal;
    float u, v, du, dv;
    int texture;
} Facet;
typedef struct
{
    float crouch, peek, step, stepping;
} Pose;
enum
{
    TREE_SHADOW = 1,
    ROCK_SHADOW = 2,
    GROUND_SHADOW = 4,
    ALL_SHADOWS = TREE_SHADOW | ROCK_SHADOW | GROUND_SHADOW
};

enum
{
    SOIL,
    BARK,
    STONE,
    MATERIALS
};
enum
{
    TRAIL_VIEW,
    RIDGE_VIEW,
    MAP_VIEW,
    VIEW_COUNT
};

static const char *viewNames[] = {"TRAIL VIEW", "RIDGE VIEW", "MAP VIEW"};

static const Vec coverRoutes[][2] = {
    {{-4.15f, 0, -.29f}, {-2.1f, 0, .45f}},
    {{-1.02f, 0, -.45f}, {1.18f, 0, -1.08f}},
    {{2.0f, 0, .85f}, {4.25f, 0, -.12f}}};
#define ROUTE_COUNT (sizeof coverRoutes / sizeof coverRoutes[0])
static Prop props[180];
static Facet clueFacets[CLUE_PROPS][3 * PROP_SIDES];
static int facetCounts[CLUE_PROPS];
static int propCount;
static Vec player, hidden;
static Pose hiddenPose;
static int coverRoute;
static float yaw, pitch, lightYaw, lightPitch, hiddenFacing;
static int flashlight = 1, found, viewMode;
static double messageUntil;
static int closeGuess;
static float coverTime;
static GLuint textures[MATERIALS];
static GLuint shadowMap;
static int shadowMapSize;
static void (APIENTRY *activeTexture)(GLenum);
static GLUquadric *quadric;
static unsigned randomState = 149u;

typedef struct
{
    struct jpeg_error_mgr base;
    jmp_buf jump;
} JpegError;

static void jpegFailure(j_common_ptr info)
{
    JpegError *error = (JpegError *)info->err;
    longjmp(error->jump, 1);
}

static float clamp(float value, float low, float high)
{
    return fmaxf(low, fminf(value, high));
}

static float noise(void)
{
    randomState = randomState * 1664525u + 1013904223u;
    return (float)(randomState >> 16) / 65535.0f;
}

static Vec direction(float heading, float elevation)
{
    Vec v = {sinf(heading) * cosf(elevation), sinf(elevation),
             -cosf(heading) * cosf(elevation)};
    return v;
}

static void look(Vec position, Vec forward)
{
    gluLookAt(position.x, position.y, position.z,
              position.x + forward.x, position.y + forward.y, position.z + forward.z,
              0, 1, 0);
}

static void makeForest(void)
{
    const Prop clues[CLUE_PROPS] = {
        {-4.0f, -3.1f, .84f, 4.8f, 1},
        {3.8f, -3.0f, .84f, 4.9f, 1},
        {-2.7f, -2.7f, 1.2f, 1.9f, 0},
        {0, -4.2f, 1.5f, 2.6f, 0},
        {2.5f, -2.5f, 1.15f, 1.8f, 0},
        {-5.2f, 3.7f, .94f, 1.1f, 0}};
    propCount = (int)(sizeof clues / sizeof clues[0]);
    memcpy(props, clues, sizeof clues);
    for (int i = 0; i < 165; ++i)
    {
        float x = (noise() - .5f) * 58, z = (noise() - .64f) * 58;
        if (fabsf(x) < 5.5f && z > -7 && z < 13)
            continue;
        int tree = noise() > .20f;
        float radius = tree ? .18f + noise() * .24f : .46f + noise() * .68f;
        float height = tree ? 3.1f + noise() * 5 : .45f + noise() * 1.25f;
        props[propCount++] = (Prop){x, z, radius, height, tree};
    }
}

static unsigned char *loadJpeg(const char *path, int *width, int *height)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return NULL;

    struct jpeg_decompress_struct decoder;
    JpegError error;
    decoder.err = jpeg_std_error(&error.base);
    error.base.error_exit = jpegFailure;
    if (setjmp(error.jump))
    {
        jpeg_destroy_decompress(&decoder);
        fclose(file);
        return NULL;
    }

    jpeg_create_decompress(&decoder);
    jpeg_stdio_src(&decoder, file);
    jpeg_read_header(&decoder, TRUE);
    decoder.out_color_space = JCS_RGB;
    jpeg_start_decompress(&decoder);
    *width = (int)decoder.output_width;
    *height = (int)decoder.output_height;
    size_t stride = (size_t)*width * 3;
    unsigned char *pixels = malloc(stride * (size_t)*height);
    if (!pixels)
    {
        jpeg_destroy_decompress(&decoder);
        fclose(file);
        return NULL;
    }
    while (decoder.output_scanline < decoder.output_height)
    {
        unsigned char *row = pixels + (size_t)decoder.output_scanline * stride;
        jpeg_read_scanlines(&decoder, &row, 1);
    }
    jpeg_finish_decompress(&decoder);
    jpeg_destroy_decompress(&decoder);
    fclose(file);
    return pixels;
}

static void uploadTexture(int type, int width, int height, const unsigned char *image)
{
    glBindTexture(GL_TEXTURE_2D, textures[type]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gluBuild2DMipmaps(GL_TEXTURE_2D, GL_RGB, width, height, GL_RGB,
                      GL_UNSIGNED_BYTE, image);
}

static void makeTextures(void)
{
    static const float color[MATERIALS][3] = {{104, 96, 72}, {115, 91, 69}, {133, 137, 135}};
    static const char *files[MATERIALS] = {"grass.jpg", "tree.jpg", "rock.jpg"};
    glGenTextures(MATERIALS, textures);
    for (int type = 0; type < MATERIALS; ++type)
    {
        int width, height;
        unsigned char *loaded = loadJpeg(files[type], &width, &height);
        if (loaded)
        {
            uploadTexture(type, width, height, loaded);
            free(loaded);
            continue;
        }
        fprintf(stderr, "Could not load %s; using the procedural fallback.\n", files[type]);

        unsigned char image[TEX_SIZE][TEX_SIZE][3];
        for (int y = 0; y < TEX_SIZE; ++y)
            for (int x = 0; x < TEX_SIZE; ++x)
            {
                float u = 2 * PI * x / TEX_SIZE, v = 2 * PI * y / TEX_SIZE;
                /* Blend broad color variation with fine, seamless detail. */
                float mottle = sinf(2 * u + v + sinf(3 * v)) * cosf(u - 3 * v);
                float grain = sinf(17 * u + 13 * v) * sinf(11 * u - 19 * v);
                float pattern = 1 + .10f * mottle + .022f * grain;
                if (type == BARK)
                {
                    float bend = .45f * sinf(v) + .22f * sinf(3 * v + u);
                    pattern += .10f * sinf(9 * u + bend) + .045f * sinf(21 * u + bend);
                }
                if (type == STONE)
                    pattern += .075f * sinf(4 * u - 3 * v + 1.6f * sinf(u + 2 * v));
                if (type == SOIL)
                    pattern += .10f * sinf(4 * u + 3 * v) * cosf(2 * u - 5 * v);
                for (int channel = 0; channel < 3; ++channel)
                    image[y][x][channel] = (unsigned char)clamp(color[type][channel] * pattern, 0, 255);
            }
        uploadTexture(type, TEX_SIZE, TEX_SIZE, &image[0][0][0]);
    }
}

static int setup(void)
{
    const GLfloat ambient[] = {.27f, .32f, .43f, 1};
    const GLfloat moon[] = {.22f, .25f, .30f, 1};
    const GLfloat warm[] = {1.0f, .84f, .61f, 1};
    GLint stencilBits;
    glGetIntegerv(GL_STENCIL_BITS, &stencilBits);
    if (stencilBits == 0)
    {
        fputs("A stencil buffer is required to draw the projected shadows.\n", stderr);
        return 0;
    }
    activeTexture = (void (APIENTRY *)(GLenum))glfwGetProcAddress("glActiveTexture");
    if (!activeTexture)
        return 0;
    glGenTextures(1, &shadowMap);
    glBindTexture(GL_TEXTURE_2D, shadowMap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_ALPHA);
    quadric = gluNewQuadric();
    if (!quadric)
        return 0;
    gluQuadricTexture(quadric, GL_TRUE);
    gluQuadricOrientation(quadric, GLU_OUTSIDE);
    gluQuadricNormals(quadric, GLU_SMOOTH);
    makeTextures();

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_NORMALIZE);
    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, warm);
    glLightf(GL_LIGHT0, GL_SPOT_CUTOFF, BEAM_ANGLE);
    glLightf(GL_LIGHT0, GL_SPOT_EXPONENT, 9);
    glLightf(GL_LIGHT0, GL_LINEAR_ATTENUATION, .025f);
    glLightf(GL_LIGHT0, GL_QUADRATIC_ATTENUATION, .004f);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, moon);
    glEnable(GL_LIGHT1);
    return 1;
}

static void material(int type, float r, float g, float b)
{
    if (type < 0)
        glDisable(GL_TEXTURE_2D);
    else
    {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, textures[type]);
    }
    glColor3f(r, g, b);
}

static void groundVertex(float x, float z)
{
    glTexCoord2f(x * .22f + z * .07f, z * .23f - x * .05f);
    glVertex3f(x, 0, z);
}

static void drawGround(void)
{
    material(SOIL, .97f, 1, .86f);
    glNormal3f(0, 1, 0);
    for (int z = -68; z < 68; ++z)
    {
        glBegin(GL_TRIANGLE_STRIP);
        for (int x = -68; x <= 68; ++x)
        {
            groundVertex(x * .5f, z * .5f);
            groundVertex(x * .5f, (z + 1) * .5f);
        }
        glEnd();
    }
}

static void hills(void)
{
    for (int ridge = 0; ridge < 3; ++ridge)
    {
        float distance = 33 + 11 * ridge;
        glColor3f(.26f + .06f * ridge, .35f + .06f * ridge, .42f + .06f * ridge);
        for (int side = 0; side < 4; ++side)
        {
            glPushMatrix();
            glRotatef(side * 90, 0, 1, 0);
            glBegin(GL_QUAD_STRIP);
            for (int x = -68; x <= 68; x += 2)
            {
                float height = 5 + ridge * 1.8f + 2.6f * sinf(.13f * x + ridge * 2) +
                               1.3f * sinf(.32f * x + side * 2) + .35f * cosf(.8f * x);
                glVertex3f(x, height, -distance);
                glVertex3f(x, -8, -distance);
            }
            glEnd();
            glPopMatrix();
        }
    }
}

static void ellipsoid(float x, float y, float z, float sx, float sy, float sz, int detail)
{
    glPushMatrix();
    glTranslatef(x, y, z);
    glScalef(sx, sy, sz);
    gluSphere(quadric, 1, detail, detail / 2);
    glPopMatrix();
}

static void upright(float y, float radius, float top, float height, int slices)
{
    glPushMatrix();
    glTranslatef(0, y, 0);
    glRotatef(-90, 1, 0, 0);
    gluCylinder(quadric, radius, top, height, slices, 5);
    /* Close the base with a downward normal, including the foliage cones. */
    gluQuadricOrientation(quadric, GLU_INSIDE);
    gluDisk(quadric, 0, radius, slices, 1);
    gluQuadricOrientation(quadric, GLU_OUTSIDE);
    glPopMatrix();
}

static Vec mixPoint(Vec a, Vec b, float t)
{
    return (Vec){a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z)};
}

static Vec ringPoint(Prop p, int index, float height, float radius)
{
    index %= PROP_SIDES;
    float angle = (float)(2 * PI * index / PROP_SIDES) + .17f;
    float irregular = p.tree ? 1 : 1 + .13f * sinf(3 * angle + p.x) + .07f * cosf(2 * angle);
    return (Vec){p.x + radius * irregular * cosf(angle), height,
                 p.z + radius * irregular * sinf(angle)};
}

static void makeClueFacets(void)
{
    for (int i = 0; i < CLUE_PROPS; ++i)
    {
        Prop p = props[i];
        const float treeHeight[] = {0, .85f};
        const float treeRadius[] = {1, .60f};
        const float rockHeight[] = {0, .24f, .70f, 1};
        const float rockRadius[] = {.68f, 1, .82f, 0};
        const float *height = p.tree ? treeHeight : rockHeight;
        const float *radius = p.tree ? treeRadius : rockRadius;
        int bands = p.tree ? 1 : 3;
        int count = 0;
        for (int band = 0; band < bands; ++band)
            for (int side = 0; side < PROP_SIDES; ++side)
            {
                Facet *face = &clueFacets[i][count++];
                Vec a = ringPoint(p, side, p.height * height[band], p.radius * radius[band]);
                Vec b = ringPoint(p, side + 1, p.height * height[band], p.radius * radius[band]);
                Vec c = ringPoint(p, side, p.height * height[band + 1], p.radius * radius[band + 1]);
                Vec d = ringPoint(p, side + 1, p.height * height[band + 1], p.radius * radius[band + 1]);
                face->corner[0] = a;
                face->corner[1] = b;
                face->corner[2] = c;
                face->corner[3] = d;
                Vec u = {b.x - a.x, b.y - a.y, b.z - a.z};
                Vec v = {c.x - a.x, c.y - a.y, c.z - a.z};
                Vec n = {v.y * u.z - v.z * u.y, v.z * u.x - v.x * u.z, v.x * u.y - v.y * u.x};
                float length = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
                face->normal = (Vec){n.x / length, n.y / length, n.z / length};
                face->u = (float)side / PROP_SIDES;
                face->v = height[band];
                face->du = 1.0f / PROP_SIDES;
                face->dv = height[band + 1] - height[band];
                face->texture = p.tree ? BARK : STONE;
            }
        facetCounts[i] = count;
    }
}

static void drawFacet(const Facet *face)
{
    const Vec *c = face->corner;
    glNormal3f(face->normal.x, face->normal.y, face->normal.z);
    for (int row = 0; row < 8; ++row)
    {
        glBegin(GL_QUAD_STRIP);
        for (int col = 0; col <= 3; ++col)
        {
            float u = col / 3.0f;
            Vec bottom = mixPoint(c[0], c[1], u), top = mixPoint(c[2], c[3], u);
            for (int edge = 0; edge <= 1; ++edge)
            {
                float v = (row + edge) / 8.0f;
                Vec p = mixPoint(bottom, top, v);
                glTexCoord2f(face->u + u * face->du, face->v + v * face->dv);
                glVertex3f(p.x, p.y, p.z);
            }
        }
        glEnd();
    }
}

static void forest(void)
{
    drawGround();
    for (int i = 0; i < propCount; ++i)
    {
        Prop p = props[i];
        if (i < CLUE_PROPS)
        {
            material(p.tree ? BARK : STONE, 1, 1, 1);
            for (int side = 0; side < facetCounts[i]; ++side)
                drawFacet(&clueFacets[i][side]);
        }
        glPushMatrix();
        glTranslatef(p.x, 0, p.z);
        if (p.tree)
        {
            if (i >= CLUE_PROPS)
            {
                material(BARK, 1, 1, 1);
                upright(-.05f, p.radius, p.radius * .53f, p.height * .85f, 13);
            }
            material(-1, .19f, .34f, .24f);
            for (int level = 0; level < 3; ++level)
                upright(p.height * (.42f + .17f * level),
                        p.height * (.24f - .049f * level), 0, p.height * .34f, 10);
        }
        else if (i >= CLUE_PROPS)
        {
            glRotatef(i * 37 % 360, 0, 1, 0);
            material(STONE, .90f, .96f, .91f);
            ellipsoid(0, p.height * .28f, 0, p.radius, p.height * .72f, p.radius * .74f, 12);
        }
        glPopMatrix();
    }
}

/* Reuse the back buffer before drawing the camera view. Only the environment
   casts here, so the map cannot reveal Bigfoot in trail view. */
static void mapFlashlight(Vec lamp, Vec beam, int w, int h, GLfloat matrix[16])
{
    int size = w < h ? w : h;
    if (size > 1536)
        size = 1536;
    glViewport(0, 0, size, size);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(2 * BEAM_ANGLE, 1, .08, 115);
    look(lamp, beam);
    glGetFloatv(GL_PROJECTION_MATRIX, matrix);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glClear(GL_DEPTH_BUFFER_BIT);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2, 4);
    forest();
    glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, shadowMap);
    if (size != shadowMapSize)
    {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                     GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
        shadowMapSize = size;
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, size, size);
    glBindTexture(GL_TEXTURE_2D, 0);
    glViewport(0, 0, w, h);
}

/* Unit zero supplies the material. Unit one compares light-space depth
   and masks the flashlight redraw, leaving the moonlit base in shadow. */
static void drawFlashlight(const GLfloat matrix[16])
{
    activeTexture(GL_TEXTURE1);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, shadowMap);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glTranslatef(.5f, .5f, .5f);
    glScalef(.5f, .5f, .5f);
    glMultMatrixf(matrix);
    glMatrixMode(GL_MODELVIEW);
    /* Capture world coordinates before the individual prop transforms. */
    for (int i = 0; i < 4; ++i)
    {
        GLfloat axis[4] = {0};
        axis[i] = 1;
        glTexGeni(GL_S + i, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
        glTexGenfv(GL_S + i, GL_EYE_PLANE, axis);
        glEnable(GL_TEXTURE_GEN_S + i);
    }
    activeTexture(GL_TEXTURE0);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, .5f);
    glEnable(GL_CULL_FACE);
    glDepthFunc(GL_EQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_LIGHT0);
    forest();
    glDisable(GL_LIGHT0);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    activeTexture(GL_TEXTURE1);
    for (int i = 0; i < 4; ++i)
        glDisable(GL_TEXTURE_GEN_S + i);
    glDisable(GL_TEXTURE_2D);
    activeTexture(GL_TEXTURE0);
}

/* An ellipsoid aligned between two joints. */
static void limb(Vec a, Vec b, float width, float depth)
{
    Vec d = {b.x - a.x, b.y - a.y, b.z - a.z};
    float length = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    glPushMatrix();
    glTranslatef((a.x + b.x) * .5f, (a.y + b.y) * .5f, (a.z + b.z) * .5f);
    if (hypotf(d.x, d.z) > .0001f)
        glRotatef(acosf(clamp(d.y / length, -1, 1)) * 180 / PI, d.z, 0, -d.x);
    ellipsoid(0, 0, 0, width, length * .5f + width * .43f, depth, 14);
    glPopMatrix();
}

/* One model animates the shadow caster and supplies the reward portrait. */
static void bigfoot(Pose pose)
{
    float hipHeight = 1.12f - .43f * pose.crouch;
    float step = sinf(pose.step) * pose.stepping;
    glPushMatrix();
    glTranslatef(.11f * pose.peek, hipHeight, 0);
    glRotatef(11 + 33 * pose.crouch, 1, 0, 0);
    glRotatef(-13 * pose.peek + 6 * step, 0, 0, 1);
    ellipsoid(0, .18f, -.05f, .45f, .35f, .33f, 18);
    ellipsoid(0, .57f, 0, .62f, .57f, .38f, 18);
    ellipsoid(0, .93f, .04f, .55f, .23f, .31f, 16);
    glPushMatrix();
    glTranslatef(0, 1.12f, .18f);
    glRotatef(35 * pose.peek - 8 * step, 0, 1, 0);
    glRotatef(-19 * pose.crouch, 1, 0, 0);
    ellipsoid(0, 0, 0, .33f, .36f, .30f, 18);
    ellipsoid(0, -.09f, .22f, .25f, .17f, .15f, 14);
    ellipsoid(0, .11f, .22f, .31f, .09f, .13f, 14);
    glPopMatrix();

    for (int side = -1; side <= 1; side += 2)
    {
        float reach = fmaxf(0, side * pose.peek);
        glPushMatrix();
        glTranslatef(side * .51f, .83f, .03f);
        glRotatef(side * (16 + 26 * reach), 0, 0, 1);
        glRotatef(-13 - 23 * reach + side * 28 * step, 1, 0, 0);
        ellipsoid(0, -.27f, 0, .24f, .39f, .24f, 14);
        glTranslatef(0, -.54f, 0);
        glRotatef(-30 - 51 * reach, 1, 0, 0);
        ellipsoid(0, -.22f, 0, .18f, .32f, .18f, 14);
        ellipsoid(0, -.49f, .04f, .17f, .18f, .15f, 14);
        glPopMatrix();
    }
    glPopMatrix();

    for (int side = -1; side <= 1; side += 2)
    {
        float swing = side * step;
        Vec hip = {side * .25f, hipHeight, -.04f};
        Vec foot = {side * .39f + .25f * swing, .14f + .15f * fmaxf(swing, 0),
                    side * .21f + .16f * swing};
        Vec knee = mixPoint(hip, foot, .48f);
        knee.z += .13f + .29f * pose.crouch;
        limb(hip, knee, .23f, .23f);
        limb(knee, foot, .18f, .18f);
        ellipsoid(foot.x, foot.y - .02f, foot.z + .11f, .20f, .12f, .34f, 14);
    }
}

/* Project the caster onto a plane by intersecting rays from the lamp. */
static void projectShadow(const GLfloat plane[4], const GLfloat lamp[4], float dot)
{
    GLfloat matrix[16];
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            matrix[column * 4 + row] = (column == row ? dot : 0) - lamp[row] * plane[column];
    glMultMatrixf(matrix);
}

static void shadowOnSurface(const GLfloat lamp[4], const GLfloat plane[4],
                            const Facet *face, int stencil)
{
    float source = plane[0] * lamp[0] + plane[1] * lamp[1] +
                   plane[2] * lamp[2] + plane[3];
    if (source <= .001f)
        return;

    /* Clip the original triangles between the receiver and the lamp.
       Leave the view matrix invertible for glClipPlane and put the
       singular shadow transform on the projection stack instead. */
    GLdouble receiver[] = {plane[0], plane[1], plane[2], plane[3]};
    GLdouble lightLimit[] = {-plane[0], -plane[1], -plane[2], source - plane[3] - .001};
    GLfloat view[16];
    glGetFloatv(GL_MODELVIEW_MATRIX, view);
    glStencilFunc(GL_ALWAYS, stencil, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-2, -2);
    glDepthFunc(GL_LEQUAL);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glMultMatrixf(view);
    projectShadow(plane, lamp, source);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glClipPlane(GL_CLIP_PLANE0, receiver);
    glClipPlane(GL_CLIP_PLANE1, lightLimit);
    glEnable(GL_CLIP_PLANE0);
    glEnable(GL_CLIP_PLANE1);
    glTranslatef(hidden.x, 0, hidden.z);
    glRotatef(hiddenFacing, 0, 1, 0);
    bigfoot(hiddenPose);
    glDisable(GL_CLIP_PLANE1);
    glDisable(GL_CLIP_PLANE0);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glDisable(GL_POLYGON_OFFSET_FILL);

    /* Redraw only the marked portion of the same receiving surface. */
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_LIGHTING);
    glDepthFunc(GL_EQUAL);
    glStencilFunc(GL_EQUAL, stencil, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    if (face)
    {
        material(face->texture, 1, 1, 1);
        drawFacet(face);
    }
    else
        drawGround();
}

static void drawShadows(const GLfloat lamp[4], int receivers)
{
    int stencil = 1;
    glDisable(GL_LIGHT0);
    glDepthMask(GL_FALSE);
    glEnable(GL_STENCIL_TEST);
    glClear(GL_STENCIL_BUFFER_BIT);
    if (receivers & GROUND_SHADOW)
    {
        const GLfloat ground[] = {0, 1, 0, 0};
        shadowOnSurface(lamp, ground, NULL, stencil++);
    }
    for (int i = 0; i < CLUE_PROPS; ++i)
    {
        if (!(receivers & (props[i].tree ? TREE_SHADOW : ROCK_SHADOW)))
            continue;
        for (int side = 0; side < facetCounts[i]; ++side)
        {
            const Facet *face = &clueFacets[i][side];
            Vec n = face->normal, p = face->corner[0];
            GLfloat plane[] = {n.x, n.y, n.z, -(n.x * p.x + n.y * p.y + n.z * p.z)};
            shadowOnSurface(lamp, plane, face, stencil++);
        }
    }
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
}

/* A small 5x7 font for the HUD and reward screen. Each integer is one row. */
static const unsigned char letters[26][7] = {
    {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30}, {14, 17, 16, 16, 16, 17, 14}, {30, 17, 17, 17, 17, 17, 30}, {31, 16, 16, 30, 16, 16, 31}, {31, 16, 16, 30, 16, 16, 16}, {14, 17, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17}, {14, 4, 4, 4, 4, 4, 14}, {7, 2, 2, 2, 2, 18, 12}, {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31}, {17, 27, 21, 21, 17, 17, 17}, {17, 25, 21, 19, 17, 17, 17}, {14, 17, 17, 17, 17, 17, 14}, {30, 17, 17, 30, 16, 16, 16}, {14, 17, 17, 17, 21, 18, 13}, {30, 17, 17, 30, 20, 18, 17}, {15, 16, 16, 14, 1, 1, 30}, {31, 4, 4, 4, 4, 4, 4}, {17, 17, 17, 17, 17, 17, 14}, {17, 17, 17, 17, 17, 10, 4}, {17, 17, 17, 21, 21, 21, 10}, {17, 17, 10, 4, 10, 17, 17}, {17, 17, 10, 4, 4, 4, 4}, {31, 1, 2, 4, 8, 16, 31}};

static void rect(float x, float y, float width, float height)
{
    glVertex2f(x, y);
    glVertex2f(x + width, y);
    glVertex2f(x + width, y + height);
    glVertex2f(x, y + height);
}

static void label(const char *text, float center, float y, float size)
{
    float x = center - (strlen(text) * 6 - 1) * size * .5f;
    glBegin(GL_QUADS);
    for (; *text; ++text, x += 6 * size)
        if (*text >= 'A' && *text <= 'Z')
            for (int row = 0; row < 7; ++row)
                for (int col = 0; col < 5; ++col)
                    if (letters[*text - 'A'][row] & (16 >> col))
                        rect(x + col * size, y + (6 - row) * size, size, size);
    glEnd();
}

static void screenCoordinates(int w, int h)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, w, 0, h, -2000, 2000);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

static void winScreen(int w, int h)
{
    float x = w * .5f;
    float size = fminf(w / 800.0f, h / 610.0f);
    glClearColor(.045f, .074f, .083f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    screenCoordinates(w, h);
    glDisable(GL_DEPTH_TEST);
    glColor3f(.105f, .19f, .19f);
    glBegin(GL_TRIANGLES);
    glVertex2f(0, 0);
    glVertex2f(w * .30f, h * .51f);
    glVertex2f(w * .74f, 0);
    glVertex2f(w * .18f, 0);
    glVertex2f(w * .79f, h * .44f);
    glVertex2f(w, 0);
    glEnd();

    glColor3f(.92f, .70f, .39f);
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(x, h * .51f);
    for (int i = 0; i <= 48; ++i)
    {
        float angle = (float)(2 * PI * i / 48);
        glVertex2f(x + 116 * size * cosf(angle), h * .51f + 116 * size * sinf(angle));
    }
    glEnd();

    /* Reveal the same model that cast the silhouette during the search. */
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    const GLfloat portraitLight[] = {-.5f, 1, 1, 0};
    glLightfv(GL_LIGHT1, GL_POSITION, portraitLight);
    glPushMatrix();
    glTranslatef(x, h * .51f - 101 * size, 0);
    glScalef(77 * size, 77 * size, 77 * size);
    glRotatef(-19, 0, 1, 0);
    glColor3f(.29f, .18f, .13f);
    bigfoot((Pose){.25f, .73f, 0, 0});
    glPopMatrix();
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);

    glColor3f(.97f, .86f, .63f);
    label("BIGFOOT FOUND", x, h * .77f, 5.2f * size);
    glColor3f(.86f, .91f, .85f);
    label("SHADOW TRACKER", x, h * .245f, 3.0f * size);
    label("R  NEW SEARCH     ESC  QUIT", x, h * .15f, 1.9f * size);
    glEnable(GL_DEPTH_TEST);
}

static void searchHud(int w, int h)
{
    float size = clamp(w / 700.0f, 1, 2);
    screenCoordinates(w, h);
    glDisable(GL_DEPTH_TEST);
    glColor3f(.065f, .105f, .12f);
    glBegin(GL_QUADS);
    rect(0, 0, w, 25 * size);
    glEnd();
    glColor3f(.88f, .92f, .83f);
    label(viewNames[viewMode], 42 * size, 9 * size, size);
    if (w >= 390)
    {
        const char *hint = "P  CHANGE VIEW     E  CHECK LOCATION";
        if (viewMode == TRAIL_VIEW)
            hint = "P  SWITCH VIEW TO CHECK LOCATION";
        else if (messageUntil > 0)
            hint = closeGuess ? "CLOSE  TRY A FEW STEPS AWAY" : "NO SIGN HERE";
        else if (!flashlight)
            hint = "F  LIGHT THE ROCKS AND TREES";
        label(hint, w * .56f, 9 * size, size);
    }
    if (viewMode == TRAIL_VIEW)
    {
        glBegin(GL_LINES);
        glVertex2f(w * .5f - 6, h * .5f);
        glVertex2f(w * .5f + 6, h * .5f);
        glVertex2f(w * .5f, h * .5f - 6);
        glVertex2f(w * .5f, h * .5f + 6);
        glEnd();
    }
    glEnable(GL_DEPTH_TEST);
}

static void drawPlayerMarker(void)
{
    glPushMatrix();
    glTranslatef(player.x, .045f, player.z);
    glRotatef(-yaw * 180 / PI, 0, 1, 0);
    glColor3f(.96f, .77f, .43f);
    glBegin(GL_LINE_LOOP);
    glVertex3f(0, 0, -.52f);
    glVertex3f(-.28f, 0, .29f);
    glVertex3f(.28f, 0, .29f);
    glEnd();
    glPopMatrix();
}

static void render(GLFWwindow *window, int receivers)
{
    int w, h;
    Vec forward = direction(yaw, pitch);
    Vec beam = direction(yaw + lightYaw, clamp(pitch + lightPitch, -1.45f, 1.45f));
    const GLfloat lamp[] = {player.x, player.y + 1.55f, player.z, 1};
    const GLfloat beamVector[] = {beam.x, beam.y, beam.z};
    const GLfloat moonDirection[] = {-.5f, 1, -.4f, 0};
    const GLfloat sky[] = {.15f, .20f, .27f, 1};
    glfwGetFramebufferSize(window, &w, &h);
    if (w < 1 || h < 1)
        return;
    glViewport(0, 0, w, h);
    if (found)
    {
        winScreen(w, h);
        return;
    }
    GLfloat lightMatrix[16];
    if (flashlight)
        mapFlashlight((Vec){lamp[0], lamp[1], lamp[2]}, beam, w, h, lightMatrix);
    glClearColor(sky[0], sky[1], sky[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    double aspect = (double)w / h;
    if (viewMode == MAP_VIEW)
        glOrtho(-10 * aspect, 10 * aspect, -10, 10, .10, 115);
    else
        gluPerspective(64, aspect, .10, 115);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    if (viewMode == TRAIL_VIEW)
        look(player, forward);
    else
    {
        Vec heading = direction(yaw, 0);
        float height = viewMode == MAP_VIEW ? 16 : 6.8f;
        float distance = viewMode == MAP_VIEW ? 3 : 5.5f;
        Vec camera = {player.x - heading.x * distance, height, player.z - heading.z * distance};
        float lead = viewMode == MAP_VIEW ? 4 : 6;
        Vec aim = {player.x + heading.x * lead - camera.x, -height,
                   player.z + heading.z * lead - camera.z};
        look(camera, aim);
    }
    hills();

    glFogfv(GL_FOG_COLOR, sky);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, 14);
    glFogf(GL_FOG_END, 58);
    glEnable(GL_FOG);
    glEnable(GL_LIGHTING);
    glLightfv(GL_LIGHT1, GL_POSITION, moonDirection);
    forest();
    if (flashlight)
    {
        glLightfv(GL_LIGHT0, GL_POSITION, lamp);
        glLightfv(GL_LIGHT0, GL_SPOT_DIRECTION, beamVector);
        drawFlashlight(lightMatrix);
    }
    if (flashlight && receivers && viewMode != TRAIL_VIEW)
        drawShadows(lamp, receivers);
    glDisable(GL_LIGHT0);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_FOG);
    if (viewMode != TRAIL_VIEW)
        drawPlayerMarker();
    searchHud(w, h);
}

/* Hold under cover, look out, then sidestep before holding again. */
static void updateBigfoot(float dt)
{
    const float legTime = COVER_HOLD + COVER_STEP;
    coverTime = fmodf(coverTime + dt, 2 * legTime);
    int from = coverTime >= legTime;
    float phase = coverTime - from * legTime;
    float cross = clamp((phase - COVER_HOLD) / COVER_STEP, 0, 1);
    float progress = cross * cross * (3 - 2 * cross);
    float peek = sinf(PI * clamp((phase - .7f) / 4.1f, 0, 1));
    float stepping = sinf(PI * cross);
    hidden = mixPoint(coverRoutes[coverRoute][from], coverRoutes[coverRoute][1 - from], progress);
    hiddenPose = (Pose){.91f - .63f * peek - .32f * stepping,
                        (from ? -1 : 1) * peek, 4 * PI * cross, stepping};
    hiddenFacing = (from ? -1 : 1) * (27 * peek - 19 * stepping);
}

static void newSearch(void)
{
    player = (Vec){0, 1.75f, 8};
    yaw = 0;
    pitch = -.08f;
    lightYaw = 0;
    lightPitch = -.10f;
    flashlight = 1;
    viewMode = TRAIL_VIEW;
    coverRoute = (int)(noise() * ROUTE_COUNT) % ROUTE_COUNT;
    coverTime = noise() > .5f ? COVER_HOLD + COVER_STEP : 0;
    updateBigfoot(0);
    found = 0;
    messageUntil = 0;
}

static int pressed(GLFWwindow *window, int key)
{
    return glfwGetKey(window, key) == GLFW_PRESS;
}

static int clearStep(float x, float z)
{
    if (fabsf(x) > 26 || fabsf(z) > 26)
        return 0;
    for (int i = 0; i < propCount; ++i)
        if (hypotf(x - props[i].x, z - props[i].z) < props[i].radius + .23f)
            return 0;
    return 1;
}

static void update(GLFWwindow *window, float dt)
{
    if (found)
        return;
    updateBigfoot(dt);
    float forward = pressed(window, GLFW_KEY_W) - pressed(window, GLFW_KEY_S);
    float sideways = pressed(window, GLFW_KEY_D) - pressed(window, GLFW_KEY_A);
    float length = hypotf(forward, sideways);
    yaw += dt * 1.5f * (pressed(window, GLFW_KEY_RIGHT) - pressed(window, GLFW_KEY_LEFT));
    pitch = clamp(pitch + dt * (pressed(window, GLFW_KEY_UP) - pressed(window, GLFW_KEY_DOWN)), -1, 1);
    lightYaw = clamp(lightYaw + dt * (pressed(window, GLFW_KEY_L) - pressed(window, GLFW_KEY_J)), -.95f, .95f);
    lightPitch = clamp(lightPitch + dt * (pressed(window, GLFW_KEY_I) - pressed(window, GLFW_KEY_K)), -.75f, .55f);
    if (length > 0)
    {
        float step = dt * 3.6f / length;
        float x = player.x + (sinf(yaw) * forward + cosf(yaw) * sideways) * step;
        float z = player.z + (-cosf(yaw) * forward + sinf(yaw) * sideways) * step;
        if (clearStep(x, player.z))
            player.x = x;
        if (clearStep(player.x, z))
            player.z = z;
    }
    if (messageUntil > 0 && glfwGetTime() >= messageUntil)
    {
        messageUntil = 0;
        glfwSetWindowTitle(window, "Appalachian Shadow | Find Bigfoot's hiding place");
    }
}

static void key(GLFWwindow *window, int code, int scan, int action, int mods)
{
    (void)scan;
    (void)mods;
    if (action != GLFW_PRESS)
        return;
    if (code == GLFW_KEY_ESCAPE)
        glfwSetWindowShouldClose(window, GLFW_TRUE);
    if (code == GLFW_KEY_R)
    {
        newSearch();
        glfwSetWindowTitle(window, "Appalachian Shadow | Find Bigfoot's hiding place");
        return;
    }
    if (found)
        return;
    if (code == GLFW_KEY_F)
        flashlight = !flashlight;
    if (code == GLFW_KEY_P)
        viewMode = (viewMode + 1) % VIEW_COUNT;
    if (code == GLFW_KEY_E && viewMode != TRAIL_VIEW)
    {
        float distance = hypotf(player.x - hidden.x, player.z - hidden.z);
        found = distance <= REACH_DISTANCE;
        closeGuess = distance <= 3.0f;
        glfwSetWindowTitle(window, found ? "Appalachian Shadow | Bigfoot found! R to search again"
                                         : closeGuess ? "Appalachian Shadow | Close! Try a few steps away."
                                         : "Appalachian Shadow | No sign here. Follow the shadow.");
        messageUntil = glfwGetTime() + 2.5;
    }
}

static int compareShadows(GLFWwindow *window, int w, int h, int receivers,
                          unsigned char *with, unsigned char *without)
{
    render(window, 0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, without);
    render(window, receivers);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, with);
    int darkened = 0;
    for (size_t i = 0; i < 4u * (size_t)w * h; i += 4)
    {
        int difference = (int)without[i] - with[i];
        darkened += difference > 2;
        if (difference < -2)
            return -1;
    }
    return darkened;
}

static void testView(int route, int endpoint)
{
    static const float vantage[][2] = {{-4.8f, -.8f}, {-3.1f, 4.4f}, {.8f, 5.0f}};
    coverRoute = route;
    coverTime = endpoint * (COVER_HOLD + COVER_STEP) + 2.0f;
    updateBigfoot(0);
    player = (Vec){vantage[route][endpoint], 1.75f, 7};
    yaw = atan2f(hidden.x - player.x, player.z - hidden.z);
    pitch = atan2f(-2.15f, hypotf(hidden.x - player.x, hidden.z - player.z)) - lightPitch;
}

/* From above, the camera sees the rear rock even when the beam cannot. */
static int testOcclusion(GLFWwindow *window, int w, int h)
{
    Prop saved[] = {props[0], props[1]};
    int count = propCount;
    props[0] = (Prop){0, -.5f, 1, 1.4f, 0};
    props[1] = (Prop){0, 1.6f, .65f, 4.5f, 0};
    makeClueFacets();
    viewMode = MAP_VIEW;
    player = (Vec){0, 1.75f, 3};
    yaw = 0;
    pitch = -.52f - lightPitch;
    unsigned char sample[3][4];
    for (int i = 0; i < 3; ++i)
    {
        flashlight = i != 0;
        propCount = i == 1 ? 1 : 2;
        render(window, 0);
        glReadPixels(w / 2, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sample[i]);
    }
    props[0] = saved[0];
    props[1] = saved[1];
    propCount = count;
    makeClueFacets();
    viewMode = TRAIL_VIEW;
    printf("Rear rock red channel: moon %u, clear %u, blocked %u\n",
           sample[0][0], sample[1][0], sample[2][0]);
    return sample[1][0] > sample[0][0] + 5 && !memcmp(sample[0], sample[2], 3);
}

static int smokeTest(GLFWwindow *window)
{
    int w, h;
    glfwGetFramebufferSize(window, &w, &h);
    size_t bytes = 4u * (size_t)w * h;
    unsigned char *litWith = malloc(bytes);
    unsigned char *litWithout = malloc(bytes);
    if (!litWith || !litWithout)
    {
        free(litWith);
        free(litWithout);
        return 0;
    }
    int clueViewsCorrect = testOcclusion(window, w, h);
    testView(1, 0);
    for (int mode = TRAIL_VIEW; mode < VIEW_COUNT; ++mode)
    {
        int darkened = compareShadows(window, w, h, ALL_SHADOWS, litWith, litWithout);
        printf("%s: %d shadow pixels\n", viewNames[viewMode], darkened);
        clueViewsCorrect &= viewMode == mode &&
                             (mode == TRAIL_VIEW ? memcmp(litWith, litWithout, bytes) == 0
                                                 : darkened > 100);
        if (mode == TRAIL_VIEW)
        {
            /* The beam should still illuminate the scene without revealing the clue. */
            flashlight = 0;
            render(window, ALL_SHADOWS);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, litWithout);
            flashlight = 1;
            int illuminated = 0;
            for (size_t i = 0; i < bytes; i += 4)
                illuminated += litWith[i] > litWithout[i] + 2;
            printf("Trail flashlight: %d illuminated pixels\n", illuminated);
            clueViewsCorrect &= illuminated > 100;
        }
        key(window, GLFW_KEY_P, 0, GLFW_PRESS, 0);
    }
    viewMode = RIDGE_VIEW;
    testView(0, 0);
    int treePixels = compareShadows(window, w, h, TREE_SHADOW, litWith, litWithout);
    testView(1, 0);
    int rockPixels = compareShadows(window, w, h, ROCK_SHADOW, litWith, litWithout);
    int groundPixels = compareShadows(window, w, h, GROUND_SHADOW, litWith, litWithout);
    printf("Grass: %d shadow pixels\n", groundPixels);
    clueViewsCorrect &= groundPixels > 100;
    printf("Tree trunks: %d shadow pixels. Boulders: %d shadow pixels.\n", treePixels, rockPixels);
    clueViewsCorrect &= treePixels > 100 && rockPixels > 100;
    for (size_t route = 0; route < ROUTE_COUNT; ++route)
        for (int endpoint = 0; endpoint < 2; ++endpoint)
        {
            testView((int)route, endpoint);
            int count = compareShadows(window, w, h, ALL_SHADOWS, litWith, litWithout);
            printf("Route %zu, cover spot %d: %d shadow pixels\n", route + 1, endpoint + 1, count);
            clueViewsCorrect &= count > 100;
        }
    testView(1, 0);
    render(window, ALL_SHADOWS);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, litWithout);
    updateBigfoot(2);
    render(window, ALL_SHADOWS);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, litWith);
    size_t movingPixels = 0;
    for (size_t i = 0; i < bytes; i += 4)
    {
        movingPixels += abs((int)litWith[i] - litWithout[i]) > 2;
    }
    printf("Pose change moved %zu shadow pixels\n", movingPixels);
    free(litWith);
    free(litWithout);
    viewMode = TRAIL_VIEW;
    Vec start = player;
    player.x = hidden.x;
    player.z = hidden.z;
    key(window, GLFW_KEY_E, 0, GLFW_PRESS, 0);
    int rejectedTrailGuess = !found;

    key(window, GLFW_KEY_P, 0, GLFW_PRESS, 0);
    player = start;
    key(window, GLFW_KEY_E, 0, GLFW_PRESS, 0);
    int rejectedDistantGuess = !found && !closeGuess;
    Vec previousCover = hidden;
    updateBigfoot(COVER_HOLD + COVER_STEP);
    player.x = previousCover.x;
    player.z = previousCover.z;
    key(window, GLFW_KEY_E, 0, GLFW_PRESS, 0);
    int rejectedOldCover = !found && closeGuess;
    player.x = hidden.x + 1.2f;
    player.z = hidden.z;
    key(window, GLFW_KEY_E, 0, GLFW_PRESS, 0);
    int acceptedCorrectGuess = found;
    unsigned char background[4], badge[4];
    render(window, ALL_SHADOWS);
    glReadPixels(0, h - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, background);
    int badgeX = w / 2 + (int)(106 * fminf(w / 800.0f, h / 610.0f));
    glReadPixels(badgeX, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, badge);
    int rewardDisplayed = background[0] < 20 && badge[0] > 200;
    key(window, GLFW_KEY_R, 0, GLFW_PRESS, 0);
    int reset = !found && viewMode == TRAIL_VIEW && player.z == 8;
    GLenum error = glGetError();
    printf("Location checks: %s. Reward screen: %s. Restart: %s. OpenGL error: %u\n",
           rejectedTrailGuess && rejectedDistantGuess && rejectedOldCover && acceptedCorrectGuess ? "pass" : "fail",
           rewardDisplayed ? "pass" : "fail", reset ? "pass" : "fail", (unsigned)error);
    return clueViewsCorrect && movingPixels > 100 && rejectedTrailGuess &&
           rejectedDistantGuess && rejectedOldCover && acceptedCorrectGuess &&
           rewardDisplayed && reset && error == GL_NO_ERROR;
}

int main(int argc, char **argv)
{
    int testing = argc == 2 && strcmp(argv[1], "--smoke-test") == 0;
    if (!glfwInit())
    {
        const char *reason = NULL;
        glfwGetError(&reason);
        fprintf(stderr, "GLFW initialization failed (%s)\n", reason ? reason : "unknown error");
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_STENCIL_BITS, 8);
    glfwWindowHint(GLFW_VISIBLE, testing ? GLFW_FALSE : GLFW_TRUE);
    GLFWwindow *window = glfwCreateWindow(1080, 720, "Appalachian Shadow | Find Bigfoot's hiding place", NULL, NULL);
    if (!window)
    {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glfwSetKeyCallback(window, key);
    int ok = setup();
    if (ok)
    {
        makeForest();
        makeClueFacets();
        randomState = testing ? 573u : (unsigned)time(NULL);
        newSearch();
        if (testing)
            ok = smokeTest(window);
        else
        {
            puts("WASD walk | Arrows look | IJKL aim flashlight | F flashlight | P change view\n"
                 "E check location in ridge or map view | R new search | Esc quit");
            double previous = glfwGetTime();
            while (!glfwWindowShouldClose(window))
            {
                glfwPollEvents();
                double now = glfwGetTime();
                update(window, clamp((float)(now - previous), 0, .05f));
                previous = now;
                render(window, ALL_SHADOWS);
                glfwSwapBuffers(window);
            }
        }
    }
    if (quadric)
        gluDeleteQuadric(quadric);
    glDeleteTextures(MATERIALS, textures);
    glDeleteTextures(1, &shadowMap);
    glfwDestroyWindow(window);
    glfwTerminate();
    return ok ? 0 : 1;
}
