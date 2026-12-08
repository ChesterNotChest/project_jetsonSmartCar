#ifndef __PM25_H__
#define __PM25_H__

/* Returned when the ADC conversion does not complete in time. */
#define PM25_INVALID (-1.0f)

void pm25_init(void);
float pm25_get_data(void);

#endif /* __PM25_H__ */
