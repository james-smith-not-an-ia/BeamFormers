// What every pass of the engine is given: the acquisition, the grids of the image and the view. The block is GpuFrame of
// src/core/Acquisition.cppm, field for field, and the functions are those of src/core, in floats.
struct Grid {
    vec4 origin;  // of voxel (0, 0, 0)
    vec4 step;
    ivec4 size;
};
layout(std140, set = 0, binding = 0) uniform Frame {
    vec4 medium;     // sound speed; nepers per metre; noise amplitude; time of the scene
    vec4 pulse;      // frequency; deviation of the envelope; sampling rate; time of the first sample
    ivec4 counts;    // elements; transmits; samples; scatterers
    ivec4 layout_;   // obstacles; transmits to form the image from; elements in a row; seed of the noise
    vec4 probe;      // centre of the probe; width of an element
    vec4 beam;       // assumed sound speed; twice the f-number; exponent of the phase coherence; lags
    vec4 transmit;   // distance of reference of a point source; aperture of the probe
    Grid grids[2];   // of the draft, of the refined image
    vec4 events[32];
    vec4 obstacles[16];
    vec4 view;       // 0 plane or 1 volume; dynamic range; gain; slabs of the refined image that are formed
    vec4 plane;      // point of the plane under the first pixel of the window; metres per pixel; pixels drawn per pixel of the window
    vec4 eye;        // and the tangent of half the field of view
    vec4 right;
    vec4 up;
    vec4 forward;
    vec4 size;       // of the image drawn; seconds; part of the volume cut away
    vec4 scope;      // where the channel data are shown, in pixels of the window
    ivec4 show;      // transmit shown; 1 wavefront, 2 channel data, 4 ring; 0 translucent or 1 brightest; steps through the volume
    vec4 lowest;     // peak the image is never dimmer than; time of the wavefront; middle of the free part of the window
    vec4 window;     // size of the window; pixels per CSS pixel; gain per metre of depth, in decibels
} frame;

struct Element {
    vec4 place;   // and the delay of the aberrating layer
    vec4 normal;
};
struct Scatterer {
    vec4 place;  // and its amplitude
    vec4 more;   // its delay
};

// What a pipeline is compiled for: its inner loops hold no branch for another choice.
layout(constant_id = 0) const int ALGORITHM = 0;     // 0 DAS, 1 DMAS, 2 CF, 3 PCF, 4 SLSC
layout(constant_id = 1) const int POINT_SOURCE = 0;  // 0 plane waves, 1 waves from a point
layout(constant_id = 2) const int WINDOW = 1;        // 0 boxcar, 1 Hann, 2 Hamming, 3 Tukey, 4 Blackman

const float PI = 3.14159265358979;

/// Metres the wavefront of a transmit has travelled when it reaches p, counted from the centre of the probe.
float sentPath(vec3 p, vec4 event) {
    return POINT_SOURCE != 0 ? length(p - event.xyz) - event.w : dot(p - frame.probe.xyz, event.xyz);
}

/// The part of an amplitude that goes from a to b through the obstacles.
float clearance(vec3 a, vec3 b) {
    float through = 1.0;
    const vec3 way = b - a;
    for (int i = 0; i < frame.layout_.x; ++i) {
        const vec4 centre = frame.obstacles[2 * i], halfSize = frame.obstacles[2 * i + 1];
        bool hit;
        if (centre.w > 0.5) {
            const vec3 safe = mix(way, vec3(1.0e-12), lessThan(abs(way), vec3(1.0e-12)));
            const vec3 first = (centre.xyz - halfSize.xyz - a) / safe, second = (centre.xyz + halfSize.xyz - a) / safe;
            const vec3 low = min(first, second), high = max(first, second);
            hit = max(max(low.x, low.y), max(low.z, 0.0)) < min(min(high.x, high.y), min(high.z, 1.0));
        } else {
            const float along = dot(way, way);
            const float place = along > 0.0 ? clamp(dot(centre.xyz - a, way) / along, 0.0, 1.0) : 0.0;
            hit = length(a + way * place - centre.xyz) < halfSize.x;
        }
        if (hit) through *= 1.0 - halfSize.w;
    }
    return through;
}

uint scramble(uint v) {
    const uint state = v * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
