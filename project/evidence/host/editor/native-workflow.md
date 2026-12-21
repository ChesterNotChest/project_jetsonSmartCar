# Windows 原生窗口流程

在 Windows Python 3.13 / Tk 8.6 上，以程序驱动实际窗口控件完成以下模拟下位机流程：首次向导逐轮测试、直行与转角动作、CHECK/SAVE、MCU 复位自动加载、L 形路线上传执行、结果读取和叠图显示。

`native_workflow.json` 记录终态、run_id、采样数、轨迹数与 Flash generation。图像通过 Windows 屏幕捕获接口取得实际窗口画面。

![原生窗口的模拟任务结果](native_mock_result.png)

同一套 UI 的异常回归、标定修正写回、串口释放和复位结果清理见 `result.json`。真实 C 进程的协议、Flash 与复位回读验证见 `../editor_c/result.json`。
