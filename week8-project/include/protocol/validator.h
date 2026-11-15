#ifndef WEEK8_PROTOCOL_VALIDATOR_H
#define WEEK8_PROTOCOL_VALIDATOR_H

#include "protocol/protocol.h"

/* 与传感器业务边界一致，而不是温度模拟器的正常波动区间。 */
#define PROTOCOL_TEMP_MIN_C (-40.0f)
#define PROTOCOL_TEMP_MAX_C 125.0f
#define PROTOCOL_INTERVAL_MIN_MS 10
#define PROTOCOL_INTERVAL_MAX_MS 60000

/* 只检查已经成功解析的请求是否满足业务约束。 */
protocol_status_t protocol_validate_request(const protocol_request_t *request);

#endif /* WEEK8_PROTOCOL_VALIDATOR_H */
