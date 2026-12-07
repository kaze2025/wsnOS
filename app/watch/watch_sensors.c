/**
 * @file watch_sensors.c
 * /vbus/sensors 的客户端，以 `sys` getter 的形式暴露。
 *
 * 设备在首次使用时打开（O_RDONLY，独占），之后永不关闭：它是产品在其整个
 * 生命周期内独占的硬件，后续会话（切换小程序、重载主界面）不应再次打开它。
 * 每个 getter 都重新读取一份快照，因此脚本看到的总是传感器任务最后写入的
 * 值。
 */

#include "wsn_config.h"

#if (CONFIG_LVGL > 0)

#include "sys_interface.h"

#include "bdd_sensors.h"

#include <string.h>

static DEV_OPEN_ID g_fid = DEV_OPEN_ID_INVALID;
static int         g_tried;

static const bdd_sensors_t *snapshot(void)
{
    static bdd_sensors_t snap;

    memset(&snap, 0, sizeof(snap));

    if (!g_tried)
    {
        g_tried = 1;
        if (bdd_sensors_open(&g_fid) != WSN_ERR_NON)
        {
            g_fid = DEV_OPEN_ID_INVALID;
            SYS_HAL->log("[watch] no /vbus/sensors device, "
                         "sensor values stay 0\r\n");
        }
    }

    if (g_fid != DEV_OPEN_ID_INVALID)
    {
        (void)bdd_sensors_read(g_fid, &snap);
    }
    return &snap;
}

/* 手表的主界面和小程序会请求的数值。每个都对应快照中的一个字段；
 * 传感器块中的其它内容一概不暴露。 */
static double get_hr(void)       { return (double)snapshot()->heart_rate;    }
static double get_spo2(void)     { return (double)snapshot()->spo2;          }
static double get_steps(void)    { return (double)snapshot()->steps;         }
static double get_step_goal(void){ return (double)snapshot()->step_goal;     }
static double get_calories(void) { return (double)snapshot()->calories;      }
static double get_sleep(void)    { return (double)snapshot()->sleep_minutes; }
static double get_stress(void)   { return (double)snapshot()->stress;        }
static double get_battery(void)  { return (double)snapshot()->battery;       }

/* C 侧（内置主界面）直接取值的入口，与上面的 getter 共用同一份快照。 */
double watch_sensors_steps(void)     { return get_steps();     }
double watch_sensors_battery(void)   { return get_battery();   }
double watch_sensors_hr(void)        { return get_hr();        }
double watch_sensors_spo2(void)      { return get_spo2();      }
double watch_sensors_calories(void)  { return get_calories();  }
double watch_sensors_sleep(void)     { return get_sleep();     }
double watch_sensors_stress(void)    { return get_stress();    }

void watch_sensors_register(void)
{
    /* 这些名字是与已安装的主界面和小程序之间的约定；每块手表上的这张表都
     * 相同，只是背后提供的数值不同。 */
    (void)sys_bindings_add_number("hr",       get_hr);
    (void)sys_bindings_add_number("spo2",     get_spo2);
    (void)sys_bindings_add_number("steps",    get_steps);
    (void)sys_bindings_add_number("stepGoal", get_step_goal);
    (void)sys_bindings_add_number("calories", get_calories);
    (void)sys_bindings_add_number("sleep",    get_sleep);
    (void)sys_bindings_add_number("stress",   get_stress);
    (void)sys_bindings_add_number("battery",  get_battery);
}

#else

void watch_sensors_register(void) { }
double watch_sensors_steps(void) { return 0.0; }
double watch_sensors_battery(void) { return 0.0; }
double watch_sensors_hr(void) { return 0.0; }
double watch_sensors_spo2(void) { return 0.0; }
double watch_sensors_calories(void) { return 0.0; }
double watch_sensors_sleep(void) { return 0.0; }
double watch_sensors_stress(void) { return 0.0; }

#endif /* CONFIG_LVGL && CONFIG_JS */
