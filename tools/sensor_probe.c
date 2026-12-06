// What a phone's motion sensors report, read from the shell with nothing installed (docs/android.md, "The
// gyroscope": the Retroid Pocket Flip 2's sensors at rest, aw-recomp#27).
//
//   NDK=<android-sdk>/ndk/<version>/toolchains/llvm/prebuilt/<host>/bin
//   $NDK/aarch64-linux-android33-clang -O2 -Wall -o sensor_probe tools/sensor_probe.c -landroid -llog -lm
//   adb push sensor_probe /data/local/tmp/ && adb shell /data/local/tmp/sensor_probe 12 50
//   adb shell /data/local/tmp/sensor_probe 45 100 csv | grep '^E,' > turn.csv
//   adb shell rm /data/local/tmp/sensor_probe
//
// Arguments: seconds (default 10), events a second asked of each sensor (default 50), and "csv".
//
// Without "csv" it prints the mean, standard deviation and last value of the accelerometer, gyroscope,
// magnetometer, gravity, linear acceleration, game rotation vector, rotation vector, geomagnetic rotation vector
// and uncalibrated gyroscope over those seconds. Run with the device lying still it shows which way the sensors
// say up is, whether a rotation vector's quaternion takes the device's axes to the world's (the gravity its third
// row implies is the accelerometer's direction) or the world's to the device's (its third column is), and how
// much gyroscope bias the sensor engine leaves.
//
// With "csv" it also prints every event of the accelerometer (1), magnetometer (2), gyroscope (4), rotation
// vector (11), game rotation vector (15) and geomagnetic rotation vector (20), one line each,
// "E,<type>,<timestamp ns>,<values>", to be read while the device is turned. The geomagnetic rotation vector
// comes from the accelerometer and the compass alone, without the gyroscope, so a turn of the hand shows in it
// the way the compass sees it, and the game rotation vector's turn (the gyroscope's) can be held against that.
// The one thing a device at rest cannot show is whether the gyroscope turns about the axes the accelerometer feels
// gravity along: turn the device to the right about the vertical (clockwise seen from above) and, in the device's
// own frame, the gyroscope's vector must point against the accelerometer's (the accelerometer reads +g along
// up). Along it, the gyroscope is reversed against the accelerometer and sideways comes out the wrong way.
#include <android/looper.h>
#include <android/sensor.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    int type;
    const char* label;
    int width;  // numbers an event carries
    const ASensor* sensor;
    long n;
    double sum[8];
    double sum2[8];
    float last[8];
} Acc;

static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(int argc, char** argv) {
    int seconds = argc > 1 ? atoi(argv[1]) : 10;
    int hz = argc > 2 ? atoi(argv[2]) : 50;
    int csv = argc > 3 && strcmp(argv[3], "csv") == 0;
    Acc acc[] = {
        {1, "accelerometer", 3}, {4, "gyroscope", 3}, {2, "magnetometer", 3}, {9, "gravity", 3},
        {10, "linear_acceleration", 3}, {15, "game_rotation_vector", 4}, {11, "rotation_vector", 5},
        {20, "geomagnetic_rotation_vector", 5}, {16, "gyroscope_uncalibrated", 6},
    };
    const int count = sizeof(acc) / sizeof(acc[0]);

    ASensorManager* mgr = ASensorManager_getInstanceForPackage("com.android.shell");
    if (!mgr) { printf("no sensor manager\n"); return 2; }
    ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    ASensorEventQueue* queue = ASensorManager_createEventQueue(mgr, looper, 3, NULL, NULL);
    if (!queue) { printf("no event queue\n"); return 3; }

    for (int i = 0; i < count; i++) {
        acc[i].sensor = ASensorManager_getDefaultSensor(mgr, acc[i].type);
        if (!acc[i].sensor) { printf("sensor type %d (%s): none\n", acc[i].type, acc[i].label); continue; }
        printf("sensor type %d (%s): name='%s' vendor='%s' handle=0x%x minDelay=%d us resolution=%.6f\n",
               acc[i].type, acc[i].label, ASensor_getName(acc[i].sensor), ASensor_getVendor(acc[i].sensor),
               ASensor_getHandle(acc[i].sensor), ASensor_getMinDelay(acc[i].sensor),
               ASensor_getResolution(acc[i].sensor));
        if (ASensorEventQueue_enableSensor(queue, acc[i].sensor) < 0) printf("  enable failed\n");
        ASensorEventQueue_setEventRate(queue, acc[i].sensor, 1000000 / hz);
    }
    fflush(stdout);

    double end = now_s() + seconds;
    ASensorEvent ev[32];
    long total = 0;
    while (now_s() < end) {
        int fd, events;
        void* data;
        if (ALooper_pollOnce(200, &fd, &events, &data) != 3) continue;
        ssize_t got;
        while ((got = ASensorEventQueue_getEvents(queue, ev, 32)) > 0) {
            for (ssize_t k = 0; k < got; k++) {
                total++;
                for (int i = 0; i < count; i++) {
                    if (ev[k].type != acc[i].type) continue;
                    Acc* a = &acc[i];
                    for (int j = 0; j < a->width; j++) {
                        float v = ev[k].data[j];
                        a->last[j] = v;
                        a->sum[j] += v;
                        a->sum2[j] += (double)v * v;
                    }
                    a->n++;
                    if (csv && (a->type == 1 || a->type == 2 || a->type == 4 || a->type == 11 || a->type == 15 || a->type == 20)) {
                        printf("E,%d,%lld", a->type, (long long)ev[k].timestamp);
                        for (int j = 0; j < a->width; j++) printf(",%.6f", ev[k].data[j]);
                        printf("\n");
                    }
                }
            }
        }
    }
    printf("events: %ld in %d s\n", total, seconds);
    for (int i = 0; i < count; i++) {
        Acc* a = &acc[i];
        if (!a->sensor) continue;
        printf("MEAN %s n=%ld:", a->label, a->n);
        for (int j = 0; j < a->width; j++) printf(" %.6f", a->n ? a->sum[j] / a->n : 0.0);
        printf("\nSTD  %s:", a->label);
        for (int j = 0; j < a->width; j++) {
            double m = a->n ? a->sum[j] / a->n : 0.0;
            double var = a->n ? a->sum2[j] / a->n - m * m : 0.0;
            printf(" %.6f", var > 0 ? sqrt(var) : 0.0);
        }
        printf("\nLAST %s:", a->label);
        for (int j = 0; j < a->width; j++) printf(" %.6f", a->last[j]);
        printf("\n");
    }
    for (int i = 0; i < count; i++) if (acc[i].sensor) ASensorEventQueue_disableSensor(queue, acc[i].sensor);
    ASensorManager_destroyEventQueue(mgr, queue);
    return 0;
}
