#include "protocol/validator.h"

#include <math.h>

/**
 * @brief 校验协议请求的合法性。
 *
 * 根据请求中的命令字，逐项检查参数是否在允许范围内。本函数只做校验，
 * 不修改任何状态，也不产生副作用，可在任意线程中安全调用（前提是
 * request 指向的内存在调用期间保持有效且不被并发修改）。
 *
 * @param[in] request 待校验的请求指针，不可为 NULL。
 *
 * @return 校验结果状态码：
 *         - PROTOCOL_STATUS_OK          校验通过，请求可被处理；
 *         - PROTOCOL_ERR_INVALID_PARAMETER 命令参数非法（越界或非有限值）；
 *         - PROTOCOL_ERR_UNKNOWN_COMMAND   命令字无法识别；
 *         - PROTOCOL_ERR_INTERNAL       内部错误（空指针或未覆盖的命令分支）。
 *
 * @note 对于无参数的命令（GET_TEMP / GET_STATUS / DIAG / QUIT），
 *       不检查请求体中的参数字段，直接视为合法。
 */
protocol_status_t protocol_validate_request(const protocol_request_t *request)
{
    /* 防御性检查：调用方传入空指针视为内部错误，避免解引用崩溃。 */
    if (request == NULL) {
        return PROTOCOL_ERR_INTERNAL;
    }

    /* 按命令字分派校验逻辑。 */
    switch (request->command) {
    case PROTOCOL_COMMAND_SET_TEMP:
        /*
         * 温度必须是有限值（排除 NaN / Inf），且落在 [MIN, MAX] 闭区间内。
         * 先判断 isfinite 可避免 NaN 参与比较时恒为 false 导致的漏判。
         */
        if (!isfinite(request->temperature_c) ||
            request->temperature_c < PROTOCOL_TEMP_MIN_C ||
            request->temperature_c > PROTOCOL_TEMP_MAX_C) {
            return PROTOCOL_ERR_INVALID_PARAMETER;
        }
        return PROTOCOL_STATUS_OK;

    case PROTOCOL_COMMAND_SET_INTERVAL:
        /* 间隔必须落在 [MIN_MS, MAX_MS] 闭区间内，防止过小或过大。 */
        if (request->interval_ms < PROTOCOL_INTERVAL_MIN_MS ||
            request->interval_ms > PROTOCOL_INTERVAL_MAX_MS) {
            return PROTOCOL_ERR_INVALID_PARAMETER;
        }
        return PROTOCOL_STATUS_OK;

    /*
     * 以下命令均无参数，无需额外校验，直接放行。
     * 合并 case 分支可减少重复代码。
     */
    case PROTOCOL_COMMAND_GET_TEMP:
    case PROTOCOL_COMMAND_GET_STATUS:
    case PROTOCOL_COMMAND_DIAG:
    case PROTOCOL_COMMAND_QUIT:
        return PROTOCOL_STATUS_OK;

    /* 显式处理未知命令，便于上层区分“非法参数”与“无法识别”。 */
    case PROTOCOL_COMMAND_UNKNOWN:
        return PROTOCOL_ERR_UNKNOWN_COMMAND;
    }

    /*
     * 兜底分支：理论上 switch 已覆盖所有枚举值，但若未来新增命令而
     * 忘记在此处理，会走到这里，返回内部错误以暴露问题。
     */
    return PROTOCOL_ERR_INTERNAL;
}