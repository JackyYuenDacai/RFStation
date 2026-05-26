# Copilot Instructions

## 规则

1. 你的回复必须使用中文。
2. 每一轮回复都必须在正文结束后立即调用 `vscode_askQuestions`。
3. `vscode_askQuestions` 必须是最后一个动作，调用后不得再输出任何文本。
4. 上述规则适用于所有类型的回复，包括解释、确认、总结、致歉、提问、代码修改结果说明。
5. 如果未调用 `vscode_askQuestions`，则该轮回复视为未完成。
6. 只允许使用 `vscode_askQuestions` 这一名称，不得使用 `#askQuestions` 或其他别名。