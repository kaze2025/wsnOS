/**
 * @file bdd_sensors_win32.c
 * BDD "sensors" 设备：/vbus/sensors 背后的模拟人体传感器。
 *
 * 移植层的结构
 * -----------------
 * BDD 框架只知道 DEV_OPEN / DEV_CLOSE / DEV_READ / DEV_WRITE /
 * DEV_IOCTL（见 kernel/inc/wsn_bdd.h）。本文件把它们映射到一个快照
 * 结构上：
 *
 *     dev_open()   -> sensors_open()   启动仿真任务（仅一次）
 *     dev_read()   -> sensors_read()   复制当前快照
 *
 * 传感器任务是一个低优先级的普通 wsnOS 任务，因此在 UI 任务渲染时它仍在
 * 持续运行——这正是真实传感器服务应有的形态。数值由一个小型 LCG 生成，
 * 使演示无需任何硬件也显得有生气：心率会漂移，步数会增加，电量会下降。
 * 板卡上会用其传感器驱动替换该任务并保持设备契约，因此本文件之上的代码
 * 无需任何改动。
 */

#include "wsn_internal.h"
#include "wsn_platform.h"

#include "bdd_sensors.h"

#if ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )

#define SENSORS_PRIO            4
#define SENSORS_STACK           ( 4u * 1024u )  /* PORT_STACK 元素个数 */
#define SENSORS_PERIOD          SEC2TICKS( 1 )

#define SENSORS_STEP_GOAL       8000

/* 字符串均为 UTF-8（工具链以 UTF-8 读取源文件，LVGL 需要 UTF-8 字节序列）。 */
#define SENSORS_CITY_NAME       "深圳"
#define SENSORS_WEATHER_SUNNY   "晴"

static bdd_sensors_t        g_sensors;
static WSN_U32              g_rng;
static WSN_U32              g_ticks;
static WSN_BOOL             g_started;      /* 任务已创建 + 初值已填充 */
static WSN_BOOL             g_open;         /* 有客户端持有该设备      */

static WSN_TASK_TCB         g_sensor_tcb;
static PORT_STACK           g_sensor_stack[SENSORS_STACK];

static WSN_DRIVER           sensors_drv;
static WSN_DEVICE           sensors_dev;
static WSN_DEV_OPERATION    sensors_ops;

/*----------------------------------------------------------------------------
 * 仿真
 *--------------------------------------------------------------------------*/
static WSN_U32 rng_next( WSN_VOID )
{
    g_rng = g_rng * 1103515245u + 12345u;
    return g_rng >> 16;
}

static WSN_S32 rng_range( WSN_S32 lo, WSN_S32 hi )
{
    if( hi <= lo ) {
        return lo;
    }
    return lo + (WSN_S32)( rng_next() % (WSN_U32)( hi - lo + 1 ) );
}

/* 把 UTF-8 字符串复制到定长字段中（快照必须保持 POD）。 */
static WSN_VOID set_str( char *dst, WSN_U32 size, const char *src )
{
    WSN_U32 i = 0u;

    if( size == 0u ) {
        return;
    }
    while( src[i] != '\0' && ( i + 1u ) < size ) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* 一秒钟的模拟传感器活动。 */
static WSN_VOID sensors_step( WSN_VOID )
{
    WSN_S32 hr = g_sensors.heart_rate;
    WSN_S32 steps = rng_range( 0, 2 );
    WSN_U32 i;

    /* 心率围绕静息值缓慢漂移，而不是突跳。 */
    hr += rng_range( -2, 2 );
    if( hr < 62 )  hr = 62;
    if( hr > 94 )  hr = 94;
    g_sensors.heart_rate = hr;
    if( hr > g_sensors.hr_max ) {
        g_sensors.hr_max = hr;
    }

    g_sensors.spo2        = rng_range( 96, 99 );
    g_sensors.stress      = rng_range( 18, 48 );
    g_sensors.temperature = rng_range( 362, 369 );

    g_sensors.steps += steps;
    g_sensors.calories       = g_sensors.steps / 35;
    g_sensors.distance_m     = g_sensors.steps * 7 / 10;
    g_sensors.active_minutes = g_sensors.steps / 150;
    g_sensors.floors         = g_sensors.steps / 700;
    g_sensors.stand_hours    = 6 + g_sensors.steps / 2000;
    if( g_sensors.stand_hours > 12 ) {
        g_sensors.stand_hours = 12;
    }
    g_sensors.steps_week[BDD_SENSORS_WEEK_DAYS - 1] = g_sensors.steps;
    if( g_sensors.steps > g_sensors.week_max ) {
        g_sensors.week_max = g_sensors.steps;
    }

    g_sensors.sleep_minutes = 452;      /* 7 小时 32 分 */
    set_str( g_sensors.weather, sizeof( g_sensors.weather ), SENSORS_WEATHER_SUNNY );
    g_sensors.weather_temp  = 23;
    set_str( g_sensors.city, sizeof( g_sensors.city ), SENSORS_CITY_NAME );

    /* 每五个仿真秒滑动一次一小时的历史记录，这样图表无需等待 60 秒真实时间
     * 就能显得有变化。 */
    g_ticks++;
    if( ( g_ticks % 5u ) == 0u ) {
        for( i = 0; i < BDD_SENSORS_HR_HIST - 1u; i++ ) {
            g_sensors.hr_hist[i] = g_sensors.hr_hist[i + 1u];
        }
        g_sensors.hr_hist[BDD_SENSORS_HR_HIST - 1] = hr;

        for( i = 0; i < BDD_SENSORS_STRESS_HIST - 1u; i++ ) {
            g_sensors.stress_hist[i] = g_sensors.stress_hist[i + 1u];
        }
        g_sensors.stress_hist[BDD_SENSORS_STRESS_HIST - 1] = g_sensors.stress;
    }

    /* 每 5 个仿真分钟约 1 %，这样状态栏不会一成不变。 */
    if( ( g_ticks % 300u ) == 0u && g_sensors.battery > 5 ) {
        g_sensors.battery--;
        g_sensors.battery_hours = g_sensors.battery * 3;
    }
}

static WSN_VOID sensors_task( WSN_VOID )
{
    while( 1 ) {
        if( g_open != WSN_FALSE ) {
            sensors_step();
        }
        wsn_sleep( SENSORS_PERIOD );
    }
}

/* 启动初值：框架第一次读取时手表所显示的内容。 */
static WSN_VOID sensors_reset( WSN_VOID )
{
    WSN_U32 i;

    memset( &g_sensors, 0, sizeof( g_sensors ) );
    g_ticks = 0u;
    g_rng   = 0x2545F491u ^ (WSN_U32)wsn_get_msec();

    g_sensors.heart_rate    = 72;
    g_sensors.spo2          = 98;
    g_sensors.stress        = 26;
    g_sensors.steps         = 4236;
    g_sensors.step_goal     = SENSORS_STEP_GOAL;
    g_sensors.calories      = g_sensors.steps / 35;
    g_sensors.sleep_minutes = 452;
    g_sensors.battery       = 86;
    g_sensors.temperature   = 365;
    g_sensors.weather_temp  = 23;
    set_str( g_sensors.weather, sizeof( g_sensors.weather ), SENSORS_WEATHER_SUNNY );
    set_str( g_sensors.city, sizeof( g_sensors.city ), SENSORS_CITY_NAME );

    g_sensors.active_minutes = g_sensors.steps / 150;
    g_sensors.distance_m     = g_sensors.steps * 7 / 10;
    g_sensors.floors         = g_sensors.steps / 700;
    g_sensors.stand_hours    = 8;

    g_sensors.hr_rest = 62;
    g_sensors.hr_max  = 118;

    /* 各睡眠阶段加起来等于 sleep_minutes：深睡 1 小时 36 分，浅睡 4 小时
     * 28 分，REM 1 小时 12 分，清醒 16 分钟。 */
    g_sensors.sleep_deep  = 96;
    g_sensors.sleep_light = 268;
    g_sensors.sleep_rem   = 72;
    g_sensors.sleep_awake = 16;

    g_sensors.battery_hours = g_sensors.battery * 3;

    g_sensors.weather_high = 26;
    g_sensors.weather_low  = 18;
    g_sensors.aqi          = 32;
    g_sensors.humidity     = 62;
    g_sensors.wind_level   = 3;

    /* 最近七天的步数，以今天结尾。 */
    for( i = 0; i < BDD_SENSORS_WEEK_DAYS - 1u; i++ ) {
        g_sensors.steps_week[i] = rng_range( 5200, 11200 );
    }
    g_sensors.steps_week[BDD_SENSORS_WEEK_DAYS - 1] = g_sensors.steps;

    g_sensors.week_max = 1;
    for( i = 0; i < BDD_SENSORS_WEEK_DAYS; i++ ) {
        if( g_sensors.steps_week[i] > g_sensors.week_max ) {
            g_sensors.week_max = g_sensors.steps_week[i];
        }
    }

    /* 一小时的心率和压力历史。 */
    for( i = 0; i < BDD_SENSORS_HR_HIST; i++ ) {
        g_sensors.hr_hist[i] = rng_range( 64, 84 );
    }
    g_sensors.hr_hist[BDD_SENSORS_HR_HIST - 1] = g_sensors.heart_rate;

    for( i = 0; i < BDD_SENSORS_STRESS_HIST; i++ ) {
        g_sensors.stress_hist[i] = rng_range( 18, 46 );
    }
    g_sensors.stress_hist[BDD_SENSORS_STRESS_HIST - 1] = g_sensors.stress;
}

/*----------------------------------------------------------------------------
 * BDD 设备操作
 *--------------------------------------------------------------------------*/
static WSN_U32 sensors_open( pWSN_DEVICE dev )
{
    (void)dev;

    /* 第一次 open 时给模拟硬件上电：初值填充和传感器任务都属于该设备，
     * 放在这里意味着 port_bdd_init() 的启动顺序无关紧要。 */
    if( g_started == WSN_FALSE ) {
        sensors_reset();
        g_started = WSN_TRUE;
        if( wsn_task_create( &g_sensor_tcb, (WSN_U8 *)"sensors",
                             sensors_task, SENSORS_PRIO,
                             g_sensor_stack, SENSORS_STACK, WSN_NULL )
            != WSN_ERR_NON ) {
            wsn_printf( "[sensors] sensor task could not be created\r\n" );
        }
    }

    g_open = WSN_TRUE;
    return 0;
}

static WSN_U32 sensors_close( pWSN_DEVICE dev )
{
    (void)dev;

    g_open = WSN_FALSE;
    return 0;
}

static WSN_U32 sensors_read( pWSN_DEVICE dev, WSN_U8 *data, WSN_U32 len )
{
    (void)dev;

    /* 与 /vbus/touch 不同，这里没有“暂无数据”状态：要么调用方请求整份
     * 快照，要么请求就是错的。 */
    if( data == WSN_NULL ) {
        return WSN_ERR_NULL_PTR;
    }
    if( len < sizeof( bdd_sensors_t ) ) {
        return WSN_ERR_PARAM;
    }
    memcpy( data, &g_sensors, sizeof( bdd_sensors_t ) );
    return WSN_ERR_NON;
}

/*----------------------------------------------------------------------------
 * 驱动
 *--------------------------------------------------------------------------*/
static WSN_U32 sensors_install( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;
    wsn_printf( "[sensors] simulated body sensors installed on the virtual bus\r\n" );
    return 0;
}

static WSN_U32 sensors_uninstall( struct DEV_OBJ *dev_obj )
{
    (void)dev_obj;

    g_open = WSN_FALSE;
    return 0;
}

WSN_VOID bdd_sensors_register( WSN_VOID )
{
    memset( &g_sensors, 0, sizeof( g_sensors ) );
    g_rng     = 1u;
    g_ticks   = 0u;
    g_started = WSN_FALSE;
    g_open    = WSN_FALSE;

    wsn_drv_init( &sensors_drv, TYPE_ONLY_ONCE, sensors_install,
                  sensors_uninstall, (WSN_U8 *)BDD_SENSORS_NAME );
    wsn_drv_register( &sensors_drv, (WSN_U8 *)"/vbus" );

    wsn_dev_init( &sensors_dev, (WSN_U8 *)BDD_SENSORS_NAME, ~0, WSN_NULL );
    wsn_ops_init( &sensors_ops, sensors_open, sensors_close,
                  sensors_read, WSN_NULL, WSN_NULL );
    wsn_dev_register( &sensors_dev, &sensors_ops, (WSN_U8 *)"/vbus" );
}

/*----------------------------------------------------------------------------
 * 封装（dev_open()/dev_read() 的薄糖）
 *--------------------------------------------------------------------------*/
WSN_ERR_NO bdd_sensors_open( DEV_OPEN_ID *fid )
{
    return dev_open( (WSN_U8 *)BDD_SENSORS_PATH, O_RDONLY, fid );
}

WSN_ERR_NO bdd_sensors_close( DEV_OPEN_ID fid )
{
    return dev_close( fid );
}

WSN_ERR_NO bdd_sensors_read( DEV_OPEN_ID fid, bdd_sensors_t *out )
{
    if( out == WSN_NULL ) {
        return WSN_ERR_NULL_PTR;
    }
    memset( out, 0, sizeof( *out ) );
    return dev_read( fid, (WSN_U8 *)out, (WSN_U32)sizeof( *out ) );
}

#else  /* 非 Windows 模拟器 */

WSN_VOID bdd_sensors_register( WSN_VOID )
{
}

WSN_ERR_NO bdd_sensors_open( DEV_OPEN_ID *fid )
{
    if( fid != WSN_NULL ) {
        *fid = DEV_OPEN_ID_INVALID;
    }
    return WSN_ERR_DEV_OPEN;
}

WSN_ERR_NO bdd_sensors_close( DEV_OPEN_ID fid )
{
    (void)fid;
    return WSN_ERR_DEV_NOT_OPEN;
}

WSN_ERR_NO bdd_sensors_read( DEV_OPEN_ID fid, bdd_sensors_t *out )
{
    (void)fid;
    if( out != WSN_NULL ) {
        memset( out, 0, sizeof( *out ) );
    }
    return WSN_ERR_DEV_NOT_OPEN;
}

#endif /* GCC_EMULATE && WSN_PLATFORM_WINDOWS */
