#!/usr/bin/env python3
"""
Mock AI Companion Backend Server
用于本地测试的前端模拟后端

支持:
- WebSocket 实时进度推送
- HTTP /api/chat 端点
- 多会话管理
"""

import asyncio
import json
import uuid
import re
from datetime import datetime
from typing import Dict, List

try:
    from aiohttp import web
except ImportError:
    print("请安装 aiohttp: pip3 install aiohttp")
    exit(1)

try:
    import websockets
    from websockets.asyncio.server import serve
except ImportError:
    print("请安装 websockets: pip3 install websockets")
    exit(1)

# ==================== 配置 ====================
HTTP_PORT = 9090
WS_PORT = 9091
HOST = "0.0.0.0"

# ==================== 模拟数据 ====================

# 任务状态流程
TASK_STATES = [
    {"state": "analyzing", "progress": 15, "message": "Step 1/5: Analyzing request..."},
    {"state": "planning", "progress": 30, "message": "Step 2/5: Planning solution..."},
    {"state": "executing", "progress": 50, "message": "Step 3/5: Executing task..."},
    {"state": "executing", "progress": 75, "message": "Step 4/5: Verifying results..."},
    {"state": "summarizing", "progress": 90, "message": "Step 5/5: Preparing response..."},
]

# AI 回复模板
AI_RESPONSES = {
    "hello": {
        "reply": "Hello! I'm your AI assistant. How can I help you today?",
        "summary": "Greeting exchanged"
    },
    "help": {
        "reply": "I can help you with:\n- Writing code\n- Answering questions\n- Analyzing problems\n- Executing tasks\n\nJust tell me what you need!",
        "summary": "Help provided"
    },
    "time": {
        "reply": f"The current time is {datetime.now().strftime('%H:%M:%S')}",
        "summary": "Time query answered"
    },
    "code": {
        "reply": """Here's a sample function:

```c
void example(int value) {
    if (value > 0) {
        printf("Positive: %d\\n", value);
    } else {
        printf("Non-positive: %d\\n", value);
    }
}
```

This function checks if a value is positive.""",
        "summary": "Code example provided"
    },
    "default": {
        "reply": "I understand your request. Let me process this and get back to you with a detailed response.",
        "summary": "Request processed"
    }
}

# ==================== 会话管理 ====================

class SessionManager:
    """管理多个会话"""
    
    def __init__(self):
        self.sessions: Dict[str, List[dict]] = {}
        self.max_sessions = 10
        self.max_messages_per_session = 50
    
    def create_session(self, session_id: str) -> bool:
        if len(self.sessions) >= self.max_sessions:
            return False
        if session_id not in self.sessions:
            self.sessions[session_id] = []
        return True
    
    def add_message(self, session_id: str, role: str, content: str):
        if session_id not in self.sessions:
            self.create_session(session_id)
        
        messages = self.sessions[session_id]
        if len(messages) >= self.max_messages_per_session:
            messages.pop(0)  # 移除最早的消息
        
        messages.append({
            "role": role,
            "content": content,
            "timestamp": datetime.now().isoformat()
        })
    
    def get_history(self, session_id: str) -> List[dict]:
        return self.sessions.get(session_id, [])
    
    def delete_session(self, session_id: str):
        if session_id in self.sessions:
            del self.sessions[session_id]


# 全局会话管理器
session_manager = SessionManager()


# ==================== WebSocket 处理器 ====================

async def handle_client(websocket):
    """处理单个 WebSocket 客户端连接"""
    client_id = str(uuid.uuid4())[:8]
    print(f"[{now()}] Client {client_id} connected from {websocket.remote_address}")
    
    try:
        # 发送欢迎消息
        welcome = {
            "type": "welcome",
            "client_id": client_id,
            "message": "Connected to AI Companion Backend"
        }
        await websocket.send(json.dumps(welcome))
        
        async for message in websocket:
            try:
                data = json.loads(message)
                await process_message(client_id, websocket, data)
            except json.JSONDecodeError:
                print(f"[{now()}] Invalid JSON from {client_id}: {message[:50]}...")
                error_msg = {
                    "type": "error",
                    "message": "Invalid JSON format"
                }
                await websocket.send(json.dumps(error_msg))
                
    except websockets.exceptions.ConnectionClosed:
        print(f"[{now()}] Client {client_id} disconnected")
    except Exception as e:
        print(f"[{now()}] Error with client {client_id}: {e}")


async def process_message(client_id: str, websocket, data: dict):
    """处理客户端消息"""
    msg_type = data.get("type", "chat")
    
    print(f"[{now()}] {client_id} -> {msg_type}: {data}")
    
    if msg_type == "chat":
        await handle_chat(client_id, websocket, data)
    elif msg_type == "cancel":
        await handle_cancel(client_id, websocket, data)
    elif msg_type == "session":
        await handle_session(client_id, websocket, data)
    else:
        print(f"[{now()}] Unknown message type: {msg_type}")


async def handle_chat(client_id: str, websocket, data: dict):
    """处理聊天消息"""
    user_msg = data.get("message", "")
    session_id = data.get("session_id", f"session_{client_id}")
    
    # 保存用户消息
    session_manager.add_message(session_id, "user", user_msg)
    
    # 模拟处理延迟
    await asyncio.sleep(0.3)
    
    # 发送任务进度
    for state in TASK_STATES:
        progress_msg = {
            "type": "progress",
            "task_id": f"task_{client_id}_{uuid.uuid4().hex[:4]}",
            "session_id": session_id,
            "state": state["state"],
            "progress": state["progress"],
            "current_step": state["message"]
        }
        await websocket.send(json.dumps(progress_msg))
        print(f"[{now()}] {client_id} <- progress: {state['state']} {state['progress']}%")
        
        # 模拟处理时间
        await asyncio.sleep(0.8)
    
    # 获取 AI 回复
    response = get_ai_response(user_msg)
    
    # 保存 AI 回复
    session_manager.add_message(session_id, "assistant", response["reply"])
    
    # 发送完成消息
    done_msg = {
        "type": "done",
        "task_id": f"task_{client_id}",
        "session_id": session_id,
        "reply": response["reply"],
        "summary": response["summary"]
    }
    await websocket.send(json.dumps(done_msg))
    print(f"[{now()}] {client_id} <- done: {response['summary']}")


async def handle_cancel(client_id: str, websocket, data: dict):
    """处理取消任务"""
    task_id = data.get("task_id", "")
    print(f"[{now()}] {client_id} cancelled task: {task_id}")
    
    cancel_msg = {
        "type": "cancelled",
        "task_id": task_id,
        "message": "Task cancelled by user"
    }
    await websocket.send(json.dumps(cancel_msg))


async def handle_session(client_id: str, websocket, data: dict):
    """处理会话管理"""
    action = data.get("action", "")
    session_id = data.get("session_id", "")
    
    if action == "create":
        if session_manager.create_session(session_id):
            msg = {"type": "session_created", "session_id": session_id}
        else:
            msg = {"type": "error", "message": "Max sessions reached"}
    
    elif action == "delete":
        session_manager.delete_session(session_id)
        msg = {"type": "session_deleted", "session_id": session_id}
    
    elif action == "history":
        history = session_manager.get_history(session_id)
        msg = {
            "type": "session_history",
            "session_id": session_id,
            "messages": history
        }
    
    else:
        msg = {"type": "error", "message": "Unknown session action"}
    
    await websocket.send(json.dumps(msg))
    print(f"[{now()}] {client_id} <- session: {action}")


def get_ai_response(user_message: str) -> dict:
    """根据用户消息获取 AI 回复"""
    user_msg_lower = user_message.lower()
    
    for key, response in AI_RESPONSES.items():
        if key != "default" and key in user_msg_lower:
            return response
    
    return AI_RESPONSES["default"]


def now() -> str:
    """获取当前时间字符串"""
    return datetime.now().strftime('%H:%M:%S')


# ==================== HTTP 处理器 ====================

async def handle_http_chat(request):
    """处理 HTTP POST /api/chat 请求"""
    try:
        data = await request.json()
    except json.JSONDecodeError:
        return web.json_response({"error": "Invalid JSON"}, status=400)
    
    user_msg = data.get("message", "")
    session_id = data.get("session_id", "default")
    
    print(f"[{now()}] HTTP POST /api/chat - session: {session_id}, message: {user_msg[:50]}...")
    
    session_manager.add_message(session_id, "user", user_msg)
    
    await asyncio.sleep(0.3)
    
    for state in TASK_STATES:
        print(f"[{now()}] HTTP progress: {state['state']} {state['progress']}%")
        await asyncio.sleep(0.8)
    
    response = get_ai_response(user_msg)
    session_manager.add_message(session_id, "assistant", response["reply"])
    
    result = {
        "reply": response["reply"],
        "summary": response["summary"],
        "task_id": f"task_{uuid.uuid4().hex[:8]}"
    }
    
    print(f"[{now()}] HTTP response sent: {response['summary']}")
    return web.json_response(result)


async def handle_http_health(request):
    """健康检查端点"""
    return web.json_response({"status": "ok"})


def create_http_app():
    """创建 HTTP 应用"""
    app = web.Application()
    app.router.add_post('/api/chat', handle_http_chat)
    app.router.add_get('/health', handle_http_health)
    return app


# ==================== 主函数 ====================

async def main():
    """主函数"""
    print("=" * 50)
    print("   Mock AI Companion Backend Server")
    print("=" * 50)
    print(f"Starting HTTP server on http://{HOST}:{HTTP_PORT}")
    print(f"Starting WebSocket server on ws://{HOST}:{WS_PORT}")
    print()
    print("Endpoints:")
    print(f"  HTTP: POST http://127.0.0.1:{HTTP_PORT}/api/chat")
    print(f"  WebSocket: ws://127.0.0.1:{WS_PORT}")
    print()
    print("Press Ctrl+C to stop")
    print("-" * 50)
    
    http_app = create_http_app()
    http_runner = web.AppRunner(http_app)
    await http_runner.setup()
    http_site = web.TCPSite(http_runner, HOST, HTTP_PORT)
    await http_site.start()
    
    try:
        async with serve(handle_client, HOST, WS_PORT):
            await asyncio.Future()
    except KeyboardInterrupt:
        print(f"\n[{now()}] Server stopped by user")
    except OSError as e:
        print(f"\n[{now()}] Error: {e}")
        print(f"Port may be in use. Try: lsof -i :{HTTP_PORT} | xargs kill")


if __name__ == "__main__":
    asyncio.run(main())
