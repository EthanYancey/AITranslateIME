#!/usr/bin/env python3
"""Windows 真实 TSF 最小闭环：Win32 EDIT + SendInput + 本地 mock 翻译接口。

只驱动自己启动的 Edit 窗口；不启动 Dota 2、不读游戏内存、不碰真实用户配置。
由 GitHub Windows runner 或人工在 Windows 上运行：
    python tests/app/ai_smoke.py
"""
import json
import os
import pathlib
import re
import sys
import tempfile
import threading
import time
import argparse
import ctypes

REPO = pathlib.Path(__file__).resolve().parents[2]
REPORT_PATH = pathlib.Path(os.environ.get(
    'AITRANSLATE_SMOKE_REPORT', pathlib.Path(tempfile.gettempdir()) / 'aitranslate-smoke-report.json'))
TRANSLATIONS = {
    'en': 'Hello',
    'fr': 'Bonjour',
    'ru': 'Привет',
    'de': 'Hallo',
    'ja': 'こんにちは',
    'ko': '안녕하세요',
}


def write_report(report):
    REPORT_PATH.parent.mkdir(parents=True, exist_ok=True)
    REPORT_PATH.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')


def main():
    if os.name != 'nt':
        print('ai_smoke.py 只能在 Windows 上运行')
        return 2
    sys.stdout.reconfigure(encoding='utf-8')
    parser = argparse.ArgumentParser()
    parser.add_argument('--host', choices=('edit', 'edge'), default=os.environ.get('AITRANSLATE_SMOKE_HOST', 'edit'))
    parser.add_argument('--case', choices=('nihao-down', 'ceshi-first', 'ceshi-edit'),
                        default=os.environ.get('AITRANSLATE_SMOKE_CASE', 'nihao-down'))
    args = parser.parse_args()
    sys.path.insert(0, str(REPO / 'tests' / 'app'))
    sys.path.insert(0, str(REPO / 'scripts'))
    import ime  # noqa: E402
    import importlib.util
    spec = importlib.util.spec_from_file_location('test_apps', REPO / 'scripts' / 'test-apps.py')
    test_apps = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(test_apps)
    test_apps.ime = ime

    report = {'ok': False, 'host': args.host, 'case': args.case, 'error': None, 'steps': [], 'mock_requests': [],
              'snapshots': {}}
    work = None
    method = None
    host = None
    server = None
    started = False

    class MockTranslation:
        def __init__(self):
            outer = self
            self.requests = []

            class Handler(test_apps.http.server.BaseHTTPRequestHandler):
                def do_POST(self):
                    try:
                        length = int(self.headers.get('Content-Length', '0'))
                        body = self.rfile.read(length).decode('utf-8')
                        payload = json.loads(body)
                    except Exception:
                        payload = {}
                    outer.requests.append(payload)
                    delay_ms = float(os.environ.get('AITRANSLATE_SMOKE_MOCK_DELAY_MS', '0') or '0')
                    if delay_ms > 0:
                        time.sleep(delay_ms / 1000.0)
                    content = json.dumps({'translations': TRANSLATIONS}, ensure_ascii=False)
                    response = json.dumps({'choices': [{'message': {'role': 'assistant', 'content': content}}]},
                                          ensure_ascii=False).encode('utf-8')
                    self.send_response(200)
                    self.send_header('Content-Type', 'application/json; charset=utf-8')
                    self.send_header('Content-Length', str(len(response)))
                    self.end_headers()
                    self.wfile.write(response)

                def log_message(self, *args):
                    pass

            self.httpd = test_apps.http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
            self.port = self.httpd.server_port
            threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

        def close(self):
            self.httpd.shutdown()
            self.httpd.server_close()

    def picker_title():
        if host is None:
            return ''
        try:
            picker = ime.user32.FindWindowW('MetasequoiaAiTranslatePicker', None)
            if not picker or not ime.user32.IsWindowVisible(picker):
                return ''
            buffer = ctypes.create_unicode_buffer(2048)
            ime.user32.GetWindowTextW(picker, buffer, len(buffer))
            return buffer.value
        except Exception:
            return ''

    def snapshot():
        data = {'text': None, 'state': None, 'picker_visible': False, 'mock_requests': len(server.requests)
                if server is not None else 0}
        if host is not None:
            try:
                data['text'] = host.read()
            except Exception as error:
                data['text'] = f'<error: {error}>'
            try:
                data['state'] = ime.state()
            except Exception as error:
                data['state'] = f'<error: {error}>'
            try:
                picker = ime.user32.FindWindowW('MetasequoiaAiTranslatePicker', None)
                data['picker_visible'] = bool(picker and ime.user32.IsWindowVisible(picker))
            except Exception:
                pass
            data['picker_title'] = picker_title()
        return data

    def step(name, ok, detail, data=None):
        entry = {'name': name, 'ok': bool(ok), 'detail': detail, 'snapshot': data or snapshot()}
        report['steps'].append(entry)
        print(('PASS ' if ok else 'FAIL ') + name + ': ' + detail, flush=True)
        return bool(ok)

    def wait_state(predicate, timeout=4.0, quiet=0.25):
        """Headless runner may never advance painted_generation; wait on Server state instead."""
        end = time.monotonic() + timeout
        last, since = None, time.monotonic()
        while True:
            try:
                now = ime.state()
            except ime.Blocked:
                now = None
            if now != last:
                last, since = now, time.monotonic()
            if now is not None and predicate(now) and time.monotonic() - since >= quiet:
                return now, True
            if time.monotonic() >= end:
                return now or {}, False
            time.sleep(0.05)

    try:
        server = MockTranslation()
        work = pathlib.Path(tempfile.mkdtemp(prefix=test_apps.WORK_PREFIX + 'ai-'))
        ime.kernel32.SetThreadExecutionState(0x80000003)
        method = test_apps.InputMethod(work, None)
        started = True
        method.start()
        method.configure({
            'ai_translate.enabled': True,
            'ai_translate.provider': 'custom',
            'ai_translate.endpoint': f'http://127.0.0.1:{server.port}/chat/completions',
            'ai_translate.model': 'mock-translate',
            'ai_translate.api_key': 'sk-local-smoke',
            'ai_translate.json_mode': 'off',
        })
        host = test_apps.Edge(work) if args.host == 'edge' else test_apps.Edit(work)
        host.start()
        host.focus()
        time.sleep(0.5)

        # Prove the harness is attached to the installed IME before testing AI.
        host.keys('a')
        _, connected = wait_state(lambda now: now.get('raw') == 'a', 5.0)
        if not connected:
            raise RuntimeError('测试窗口没有加载 AITranslateIME：' + json.dumps(snapshot(), ensure_ascii=False))
        host.clear()

        ceshi_case = args.case in ('ceshi-first', 'ceshi-edit')
        input_text = 'ceshi' if ceshi_case else 'nihao'
        required_candidate = '测试' if ceshi_case else None
        host.keys(input_text)
        state, ready = wait_state(
            lambda now: now.get('raw') == input_text and len(now.get('candidates', [])) >= 2 and
            (required_candidate is None or any(item.get('text') == required_candidate
                                               for item in now.get('candidates', []))), 4.0)
        candidates = [item.get('text', '') for item in state.get('candidates', [])]
        chinese = [word for word in candidates if re.search(r'[\u4e00-\u9fff]', word)]
        if not step('candidate-list', ready and len(chinese) >= 1,
                    f'raw={state.get("raw")!r}, candidates={candidates[:6]}'):
            raise RuntimeError('候选列表没有出现汉字候选')

        if args.case == 'nihao-down':
            host.keys('<down>')
            _, moved = wait_state(lambda now: now.get('selected') == 1, 2.0)
            state_down = ime.state()
            highlighted = state_down.get('candidates', [{}])[state_down.get('selected', 0)].get('text', '')
            if not step('highlight-move', moved and highlighted != candidates[0],
                         f'selected={state_down.get("selected")}, highlighted={highlighted!r}'):
                raise RuntimeError('方向键没有移动候选高亮')

        host.keys('<enter>')
        # TSF must stage the highlighted Chinese candidate, not commit raw pinyin.
        time.sleep(0.7)
        after_pick = snapshot()
        report['snapshots']['after-candidate-enter'] = after_pick
        no_raw = after_pick['text'] != input_text
        if not step('candidate-enter', no_raw, f'text after first Enter={after_pick["text"]!r}', after_pick):
            raise RuntimeError('第一次回车把原始拼音提交进了宿主')

        if args.case == 'ceshi-edit':
            host.keys(',')
            time.sleep(0.5)
            comma_state = snapshot()
            report['snapshots']['after-comma'] = comma_state
            comma_ok = comma_state['text'] in ('测试，', '测试,')
            if not step('draft-punctuation', comma_ok, f'text after comma={comma_state["text"]!r}', comma_state):
                raise RuntimeError('草稿中的标点没有生效')

            host.keys('<backspace>')
            time.sleep(0.5)
            back_state = snapshot()
            report['snapshots']['after-backspace'] = back_state
            if not step('draft-backspace', back_state['text'] == '测试',
                        f'text after Backspace={back_state["text"]!r}', back_state):
                raise RuntimeError('草稿中的 Backspace 没有删除标点')
            host.keys(',')
            time.sleep(0.5)
            again_state = snapshot()
            if not step('draft-punctuation-again', again_state['text'] in ('测试，', '测试,'),
                        f'text after second comma={again_state["text"]!r}', again_state):
                raise RuntimeError('草稿中的第二次标点没有生效')

            # Continue the same draft with a second pinyin word. The comma must
            # survive: it proves the Server draft stayed in step with the local
            # punctuation edit before the next candidate selection.
            host.keys('nihao')
            second_state, second_ready = wait_state(
                lambda now: now.get('raw') == 'nihao' and any(
                    item.get('text') == '你好' for item in now.get('candidates', [])), 4.0)
            second_candidates = [item.get('text', '') for item in second_state.get('candidates', [])]
            if not step('draft-second-candidate-list', second_ready,
                        f'raw={second_state.get("raw")!r}, candidates={second_candidates[:6]}', snapshot()):
                raise RuntimeError('草稿中的第二个词没有出现候选')
            host.keys('<enter>')
            time.sleep(0.7)
            second_pick = snapshot()
            report['snapshots']['after-second-candidate-enter'] = second_pick
            if not step('draft-second-candidate-enter', second_pick['text'] == '测试，你好',
                        f'text after second candidate Enter={second_pick["text"]!r}', second_pick):
                raise RuntimeError('草稿中的逗号或第二个候选没有接在原文后面')
            host.keys(',')
            time.sleep(0.5)
            second_comma = snapshot()
            if not step('draft-second-punctuation', second_comma['text'] in ('测试，你好，', '测试，你好,'),
                        f'text after second comma={second_comma["text"]!r}', second_comma):
                raise RuntimeError('第二个词后的标点没有进入草稿')
            host.keys('<backspace>')
            time.sleep(0.5)
            second_back = snapshot()
            if not step('draft-second-backspace', second_back['text'] == '测试，你好',
                        f'text after third Backspace={second_back["text"]!r}', second_back):
                raise RuntimeError('草稿中的 Backspace 没有删除标点')
            host.keys('<backspace>')
            time.sleep(0.5)
            third_back = snapshot()
            if not step('draft-backspace-character', third_back['text'] == '测试，你',
                        f'text after second Backspace={third_back["text"]!r}', third_back):
                raise RuntimeError('草稿中的 Backspace 没有删除最后一个字符')

        host.keys('<enter>')
        picker_up = test_apps.wait_until(lambda: snapshot()['picker_visible'], 3.0, 0.05)
        picker_state = snapshot()
        report['snapshots']['after-second-enter'] = picker_state
        if not step('second-enter-picker', picker_up,
                    f'picker_visible={picker_state["picker_visible"]}', picker_state):
            raise RuntimeError('第二次回车没有打开语种下拉')

        request_ok = test_apps.wait_until(lambda: len(server.requests) >= 1, 3.0, 0.05)
        report['mock_requests'] = server.requests
        if not step('translation-request', request_ok, f'mock requests={len(server.requests)}'):
            raise RuntimeError('语种下拉打开后没有向配置的端点发出翻译请求')

        delay_ms = float(os.environ.get('AITRANSLATE_SMOKE_MOCK_DELAY_MS', '0') or '0')
        if delay_ms > 0:
            pending = test_apps.wait_until(lambda: '译文生成中' in picker_title(), 1.5, 0.02)
            titles = []
            for _ in range(8):
                titles.append(picker_title())
                time.sleep(0.06)
            animated = pending and len({title for title in titles if '译文生成中' in title}) >= 2
            step('picker-pending-animation', animated,
                 f'pending={pending}, distinct_titles={len(set(titles))}, sample={titles[0]!r}')
        expected_picker_text = list(TRANSLATIONS.values())
        translations_shown = test_apps.wait_until(
            lambda: all(text in picker_title() for text in expected_picker_text), 5.0, 0.05)
        final_title = picker_title()
        step('picker-translations', translations_shown, f'picker title={final_title!r}', snapshot())

        if args.case in ('ceshi-first', 'ceshi-edit'):
            expected_target = 'Hello'
            host.keys('<enter>')
        else:
            expected_target = 'Bonjour'
            host.keys('<down>')
            time.sleep(0.1)
            host.keys('<enter>')
        applied = test_apps.wait_until(lambda: host.read() == expected_target, 10.0, 0.1)
        applied_state = snapshot()
        report['snapshots']['after-confirm'] = applied_state
        if not step('confirm-translation', applied, f'text after confirm={applied_state["text"]!r}', applied_state):
            raise RuntimeError(f'确认目标语言后文本框没有得到 {expected_target}')

        host.keys('<enter>')
        newline = test_apps.wait_until(lambda: host.read() == f'{expected_target}\n', 3.0, 0.05)
        final_state = snapshot()
        report['snapshots']['after-final-enter'] = final_state
        step('host-enter', newline, f'text after final Enter={final_state["text"]!r}', final_state)
        report['ok'] = newline
    except Exception as error:
        report['error'] = f'{type(error).__name__}: {error}'
        print('ERROR ' + report['error'], flush=True)
        report['snapshots']['error-state'] = snapshot()
    finally:
        report['mock_requests'] = server.requests if server is not None else []
        try:
            if host is not None:
                host.close()
        finally:
            if method is not None and started:
                try:
                    method.restore()
                except Exception as error:
                    report['restore_error'] = f'{type(error).__name__}: {error}'
            if server is not None:
                server.close()
            if work is not None:
                test_apps.shutil.rmtree(work, ignore_errors=True)
        write_report(report)
    return 0 if report['ok'] else 1


if __name__ == '__main__':
    sys.exit(main())

