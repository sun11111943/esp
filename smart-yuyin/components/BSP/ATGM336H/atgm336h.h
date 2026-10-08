#ifndef __ATGM336H_H__
#define __ATGM336H_H__

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define USART_REC_LEN      200
#define EN_USART1_RX       1

#define GPS_Buffer_Length  80
#define UTCTime_Length     11
#define latitude_Length    16
#define N_S_Length         2
#define longitude_Length   16
#define E_W_Length         2

typedef struct SaveData
{
    char GPS_Buffer[GPS_Buffer_Length];
    bool isGetData;
    bool isParseData;
    char UTCTime[UTCTime_Length];
    char latitude[latitude_Length];
    char N_S[N_S_Length];
    char longitude[longitude_Length];
    char E_W[E_W_Length];
    bool isUsefull;
} _SaveData;

typedef struct _LatitudeAndLongitude_s
{
    float latitude;
    float longitude;
    char N_S;
    char E_W;
} LatitudeAndLongitude_s;

typedef struct
{
    float latitude;
    float longitude;
    char north_south;
    char east_west;
    uint32_t timestamp_ms;
} atgm336h_location_t;

extern char rxdatabufer;
extern uint16_t point1;
extern _SaveData Save_Data;
extern LatitudeAndLongitude_s g_LatAndLongData;
extern bool gps_data_valid;

esp_err_t ATGM336H_Init(void);
void atgm336h_init(void);
void clrStruct(void);
void parseGpsBuffer(void);
bool ATGM336H_GetLatestLocation(atgm336h_location_t *location);
void ATGM336H_Task_Run(void *arg);

#endif
