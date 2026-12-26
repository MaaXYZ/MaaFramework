import assert from 'node:assert/strict'
import { join } from 'path'
import { tmpdir } from 'node:os'
import './maa-client.ts'
import { expectRegistrationError } from './custom-registration.ts'
import { runApiContractTests } from './api-contract.ts'

import * as fs from 'fs/promises'

const binaryDir = process.env.MAAFW_BINARY_PATH ?? '../../install/bin'
const logDir = join(tmpdir(), `maafw-node-tests-${process.pid}`)

let analyzed = false
let runned = false

const myReco: maa.CustomRecognitionCallback = async self => {
    console.log('on myReco')
    const entry = 'ColorMatch'
    const ppover = {
        ColorMatch: {
            recognition: 'ColorMatch',
            lower: [100, 100, 100],
            upper: [255, 255, 255],
            action: 'Click'
        }
    }

    await self.context.run_task(entry, ppover)
    const action_detail = await self.context.run_action(
        entry,
        [114, 514, 191, 810],
        'RunAction Detail',
        ppover
    )
    console.log('action_detail:', action_detail)
    const reco_detail = await self.context.run_recognition(entry, self.image, ppover)
    console.log('reco_detail:', reco_detail)

    const new_ctx = self.context.clone()
    new_ctx.override_pipeline({
        TaskA: {},
        TaskB: {}
    })
    new_ctx.override_next(self.task, ['TaskA', 'TaskB'])

    const node_id = new_ctx.tasker.latest_node('ColorMatch')
    const node_detail = node_id ? new_ctx.tasker.node_detail(node_id) : null
    console.log('node_detail:', node_detail)

    const new_task_detail = new_ctx.tasker.task_detail(new_ctx.task_id)
    console.log('new_task_detail:', new_task_detail)

    analyzed = true

    return [
        [11, 4, 5, 14],
        JSON.stringify({
            $all: [
                { box: [11, 4, 5, 14], detail: { message: 'first' } },
                { box: [21, 24, 25, 34], detail: { message: 'second' } }
            ]
        })
    ]
}

const myAct: maa.CustomActionCallback = async self => {
    console.log('on myAct')
    const ctrl = self.context.tasker.controller
    if (!ctrl) {
        return false
    }
    await ctrl.post_screencap().wait()
    const new_image = ctrl.cached_image
    await ctrl.post_click(191, 98).wait()
    await ctrl.post_swipe(100, 200, 300, 400, 100).wait()
    await ctrl.post_input_text('Hello World!').wait()
    await ctrl.post_click_key(32).wait()
    await ctrl.post_touch_down(1, 100, 100, 0).wait()
    await ctrl.post_touch_move(1, 200, 200, 0).wait()
    await ctrl.post_touch_up(1).wait()
    await ctrl.post_start_app('aaa').wait()
    await ctrl.post_stop_app('bbb').wait()
    await ctrl.post_inactive().wait()

    const cached_image = ctrl.cached_image
    const connected = ctrl.connected
    const uuid = ctrl.uuid
    ctrl.screenshot_target_long_side = 1080
    ctrl.screenshot_target_short_side = 720
    ctrl.screenshot_resize_method = 3 // INTER_AREA

    runned = true

    return true
}

async function api_test() {
    assert.equal(typeof maa.BrowserController, 'function')
    assert.equal(maa.BrowserInputMethod.Mouse, '1')
    assert.equal(maa.BrowserInputMethod.Touch, '2')
    for (const mode of Object.values(maa.BrowserConnectionMode)) {
        assert.throws(() => new maa.BrowserController('', { mode }), /failed to create instance/)
    }
    const launcher = new maa.BrowserController('', {
        mode: maa.BrowserConnectionMode.Launch,
        url: 'https://example.org/',
        executable: '__maa_missing_browser__',
        headless: true
    })
    assert.equal(JSON.parse(launcher.info!).mode, 'Launch')
    assert.equal(await launcher.post_connection().wait().failed, true)
    launcher.destroy()
    const endpoint = new maa.BrowserController('chosen', {
        mode: maa.BrowserConnectionMode.Endpoint,
        endpoint: 'http://127.0.0.1:9222'
    })
    assert.equal(JSON.parse(endpoint.info!).mode, 'Endpoint')
    endpoint.destroy()
    const connection = { user_data_dir: '__maa_missing_chrome_profile__' }
    assert.equal(await maa.BrowserController.find(connection), null)
    assert.throws(() => new maa.BrowserController('x\0y'), /NUL/)
    assert.throws(() => new maa.BrowserController('x', { mode: 0.5 }), /integer/)
    const browser = new maa.BrowserController('missing-page', connection, maa.BrowserInputMethod.Touch)
    assert.equal(browser.connected, false)
    assert.equal(await browser.post_connection().wait().failed, true)
    assert.equal(await browser.post_inactive().wait().succeeded, true)
    browser.destroy()

    assert.equal(typeof maa.HarmonyOSController, 'function')
    assert.equal(maa.HarmonyOSScreencapMethod.Default, '3')
    assert.equal(maa.HarmonyOSInputMethod.Default, '1')
    assert.throws(
        () => new maa.HarmonyOSController('__maa_definitely_missing_hdc__', 'offline-test-device', '4'),
        /failed to create instance/
    )
    assert.throws(
        () => new maa.HarmonyOSController('__maa_definitely_missing_hdc__', 'offline-test-device', undefined, undefined, '[]'),
        /failed to create instance/
    )

    const harmonyos = new maa.HarmonyOSController('__maa_definitely_missing_hdc__', 'offline-test-device')
    assert.equal(harmonyos.connected, false)
    assert.equal(await harmonyos.post_connection().wait().failed, true)
    assert.equal(harmonyos.connected, false)
    assert.equal(await harmonyos.post_inactive().wait().succeeded, true)
    harmonyos.destroy()

    // HarmonyOSController.find: null means "no usable hdc", [] means "no device
    // online"; a nonexistent path must resolve to null instead of throwing.
    assert.equal(typeof maa.HarmonyOSController.find, 'function')
    assert.equal(await maa.HarmonyOSController.find('__maa_definitely_missing_hdc__'), null)

    const r1 = new maa.Resource()
    r1.inference_execution_provider = 'DirectML'
    r1.inference_execution_provider = 'WebGPU'
    r1.inference_execution_provider = 'OpenVINO'
    r1.inference_device = 'CPU'
    const logNames = await fs.readdir(logDir)
    const openvinoLogs = (
        await Promise.all(
            logNames.filter(name => name.endsWith('.log')).map(name => fs.readFile(join(logDir, name), 'utf8'))
        )
    ).join('\n')
    assert.match(openvinoLogs, /inference_ep_=7/)
    r1.inference_execution_provider = 'CoreML'
    r1.inference_execution_provider = 'Auto'
    r1.destroy()

    const r2 = new maa.Resource()
    r2.inference_execution_provider = 'CPU'
    r2.inference_execution_provider = 'DirectML'
    r2.inference_device = 114514
    r2.inference_execution_provider = 'CPU'
    const failedLoad = await r2.post_bundle('/path/to/resource').wait()
    const loadDetail = r2.get_load_detail(failedLoad.id)
    assert.ok(loadDetail)
    const loadId: number = loadDetail.res_id
    assert.equal(loadId, Number(failedLoad.id))
    assert.equal(loadDetail.status, failedLoad.status)
    assert.equal(loadDetail.type, 'Bundle')
    assert.ok(loadDetail.errors.length > 0)
    r2.destroy()

    const resource = new maa.Resource()
    resource.add_sink((res, msg) => {
        console.log(msg)
    })
    console.log('rsource', resource)

    const dbg_controller = new maa.DbgController(
        join(binaryDir, '..', 'test', 'PipelineSmoking', 'Screenshot')
    )
    dbg_controller.add_sink((res, msg) => {
        console.log(msg)
    })
    console.log('controller', dbg_controller)
    await dbg_controller.post_connection().wait()

    const tasker = new maa.Tasker()
    tasker.add_sink(msg => {
        console.log(msg)
    })
    console.log('tasker', tasker)
    tasker.resource = resource
    tasker.controller = dbg_controller

    if (!tasker.inited) {
        console.log('failed to init tasker')
        process.exit(1)
    }

    resource.register_custom_action('MyAct', myAct)
    resource.register_custom_recognition('MyRec', myReco)
    resource.register_custom_recognition('ResourceCaseSensitive', myReco)
    resource.register_custom_action('resourcecasesensitive', myAct)

    for (const { register, expectedMessage } of [
        {
            register: () => resource.register_custom_action('MyAct', myAct),
            expectedMessage: "Custom name is already registered: 'MyAct'"
        },
        {
            register: () => resource.register_custom_recognition('MyRec', myReco),
            expectedMessage: "Custom name is already registered: 'MyRec'"
        },
        {
            register: () => resource.register_custom_action('MyRec', myAct),
            expectedMessage: "Custom name is already registered: 'MyRec'"
        },
        {
            register: () => resource.register_custom_recognition('MyAct', myReco),
            expectedMessage: "Custom name is already registered: 'MyAct'"
        },
        {
            register: () => resource.register_custom_action('', myAct),
            expectedMessage: 'Custom name must not be empty'
        },
        {
            register: () => resource.register_custom_recognition('', myReco),
            expectedMessage: 'Custom name must not be empty'
        }
    ]) {
        expectRegistrationError(register, expectedMessage)
    }

    const ppover = {
        Entry: { next: 'Rec' },
        Rec: {
            recognition: 'Custom',
            custom_recognition: 'MyRec',
            action: 'Custom',
            custom_action: 'MyAct',
            custom_action_param: '哈哈哈(*´▽｀)ノノ',
            index: -1
        }
    }

    let detail = await tasker.post_task('Entry', ppover).wait().get()
    if (!detail) {
        console.log('pipeline failed')
        process.exit(1)
    }
    console.log('pipeline detail:', detail)

    const rec_node_id = detail.nodes.find(id => tasker.node_detail(id)?.name === 'Rec')
    const rec_node = rec_node_id === undefined ? null : tasker.node_detail(rec_node_id)
    const reco_detail = rec_node?.reco ?? null
    console.log('reco detail:', reco_detail)
    if (!reco_detail || !reco_detail.hit) {
        console.log('custom recognition should hit')
        process.exit(1)
    }
    const multi_detail = Array.isArray(reco_detail.detail) ? null : reco_detail.detail
    if (!multi_detail || multi_detail.all.length !== 2 || multi_detail.filtered.length !== 2) {
        console.log('custom recognition should return 2 results')
        process.exit(1)
    }
    if (JSON.stringify(multi_detail.best?.box) !== JSON.stringify([21, 24, 25, 34])) {
        console.log('index -1 should select the second result')
        process.exit(1)
    }

    tasker.resource?.post_bundle('/path/to/resource')
    tasker.clear_cache()
    const inited = tasker.inited
    const running = tasker.running

    maa.Global.save_draw = true
    maa.Global.stdout_level = 'All'
    maa.Global.log_dir = logDir

    const devices = await maa.AdbController.find()
    console.log('devices', devices)
    const desktop = await maa.Win32Controller.find()
    console.log('desktop', desktop)
    const gamescope = await maa.LinuxController.find_gamescope_instances()
    console.log('gamescope', gamescope)

    if (!analyzed || !runned) {
        console.log('failed to run custom recognition or action')
        process.exit(1)
    }
}

async function custom_ctrl_test() {
    console.log('test_custom_controller')

    const myCtrl = new MyController()

    const ctrl = new maa.CustomController(
        myCtrl
        // you also can directly extends, implements and instants
        // new (class MyController extends maa.CustomControllerActorDefaultImpl {
        //     ...
        // })()
    )
    let ret = await ctrl.post_connection().wait().succeeded
    const uuid = ctrl.uuid
    ret &&= await ctrl.post_start_app('custom_aaa').wait().succeeded
    ret &&= await ctrl.post_stop_app('custom_bbb').wait().succeeded
    const image_job = await ctrl.post_screencap().wait()
    ret &&= image_job.succeeded
    console.log('image', image_job.get())
    ret &&= await ctrl.post_click(100, 200).wait().succeeded
    ret &&= await ctrl.post_swipe(100, 200, 300, 400, 200).wait().succeeded
    ret &&= await ctrl.post_touch_down(1, 100, 100, 0).wait().succeeded
    ret &&= await ctrl.post_touch_move(1, 200, 200, 0).wait().succeeded
    ret &&= await ctrl.post_touch_up(1).wait().succeeded
    ret &&= await ctrl.post_click_key(32).wait().succeeded
    ret &&= await ctrl.post_input_text('Hello World!').wait().succeeded
    ret &&= await ctrl.post_inactive().wait().succeeded

    console.log('controller count', myCtrl.count, 'ret', ret)

    if (!ret) {
        throw new Error('Custom controller operation failed')
    }
}

async function win32_relative_move_test() {
    console.log('test_win32_relative_move')

    const desktop = await maa.Win32Controller.find()
    if (!desktop?.length) {
        console.log('skip: no desktop windows found')
        return
    }

    let ctrl: maa.Win32Controller | null = null
    let target: maa.DesktopDevice | null = null
    for (const device of desktop) {
        try {
            ctrl = new maa.Win32Controller(
                device[0],
                maa.Win32ScreencapMethod.Background,
                maa.Win32InputMethod.Seize,
                maa.Win32InputMethod.Seize
            )
            target = device
            break
        }
        catch {
            continue
        }
    }

    if (!ctrl || !target) {
        console.log('skip: failed to create win32 controller')
        return
    }

    let ret = await ctrl.post_connection().wait().succeeded
    ret &&= await ctrl.post_relative_move(0, 0).wait().succeeded
    console.log('target window', target[2] || '(no name)', 'ret', ret)

    if (!ret) {
        console.log('failed to run win32 relative_move')
        process.exit(1)
    }
}

function win32_interception_enum_test() {
    console.log('test_win32_interception_enum')
    if (maa.Win32InputMethod.Interception !== String(1 << 9)) {
        console.log('unexpected Win32InputMethod.Interception', maa.Win32InputMethod.Interception)
        process.exit(1)
    }
}

function linux_enum_test() {
    console.log('test_linux_enum')
    if (maa.LinuxScreencapMethod.PipeWire !== String(1 << 2)) {
        console.log('unexpected LinuxScreencapMethod.PipeWire', maa.LinuxScreencapMethod.PipeWire)
        process.exit(1)
    }
    if (maa.LinuxInputMethod.Libei !== String(1 << 2)) {
        console.log('unexpected LinuxInputMethod.Libei', maa.LinuxInputMethod.Libei)
        process.exit(1)
    }
}

class MyController implements maa.CustomControllerActor {
    count = 0

    connect(): maa.MaybePromise<boolean> {
        console.log('on MyController.connect')
        this.count += 1
        return true
    }
    connected(): maa.MaybePromise<boolean> {
        console.log('on MyController.connected')
        return true
    }
    request_uuid(): maa.MaybePromise<string | null> {
        console.log('on MyController.request_uuid')
        // this.count += 1
        return '12345678'
    }
    start_app(intent: string): maa.MaybePromise<boolean> {
        console.log('on MyController.start_app, intent', intent)
        this.count += 1
        return true
    }
    stop_app(intent: string): maa.MaybePromise<boolean> {
        console.log('on MyController.stop_app, intent', intent)
        this.count += 1
        return true
    }
    screencap(): maa.MaybePromise<maa.ImageData | null> {
        console.log('on MyController.screencap')
        this.count += 1
        return fs.readFile(new URL('./empty.png', import.meta.url)).then(data => Uint8Array.from(data).buffer)
    }
    click(x: number, y: number): maa.MaybePromise<boolean> {
        console.log('on MyController.click, x', x, 'y', y)
        this.count += 1
        return true
    }
    swipe(
        x1: number,
        y1: number,
        x2: number,
        y2: number,
        duration: number
    ): maa.MaybePromise<boolean> {
        console.log(
            'on MyController.swipe, x1',
            x1,
            'y1',
            y1,
            'x2',
            x2,
            'y2',
            y2,
            'duration',
            duration
        )
        this.count += 1
        return true
    }
    touch_down(contact: number, x: number, y: number, pressure: number): maa.MaybePromise<boolean> {
        console.log(
            'on MyController.touch_down, contact',
            contact,
            'x',
            x,
            'y',
            y,
            'pressure',
            pressure
        )
        this.count += 1
        return true
    }
    touch_move(contact: number, x: number, y: number, pressure: number): maa.MaybePromise<boolean> {
        console.log(
            'on MyController.touch_move, contact',
            contact,
            'x',
            x,
            'y',
            y,
            'pressure',
            pressure
        )
        this.count += 1
        return true
    }
    touch_up(contact: number): maa.MaybePromise<boolean> {
        console.log('on MyController.touch_up, contact', contact)
        this.count += 1
        return true
    }
    click_key(keycode: number): maa.MaybePromise<boolean> {
        console.log('on MyController.click_key, keycode', keycode)
        this.count += 1
        return true
    }
    input_text(text: string): maa.MaybePromise<boolean> {
        console.log('on MyController.input_text, text', text)
        this.count += 1
        return true
    }
    key_down(keycode: number): maa.MaybePromise<boolean> {
        console.log('on MyController.key_down, keycode', keycode)
        this.count += 1
        return true
    }
    key_up(keycode: number): maa.MaybePromise<boolean> {
        console.log('on MyController.key_up, keycode', keycode)
        this.count += 1
        return true
    }
}

async function main() {
    console.log('MaaFw Version:', maa.Global.version)
    // console.log('MaaFw Role', maa.AgentRole)

    maa.Global.config_init_option(binaryDir)
    maa.Global.log_dir = logDir

    await runApiContractTests()
    await api_test()
    await win32_relative_move_test()
    win32_interception_enum_test()
    linux_enum_test()
    await custom_ctrl_test()

    process.exit(0)
}

main()
