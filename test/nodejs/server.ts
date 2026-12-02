import assert from 'node:assert/strict'
import './maa-server.ts'
import { expectRegistrationError } from './custom-registration.ts'

const myReco: maa.CustomRecognitionCallback = () => [[0, 0, 0, 0], 'NodeServerRec']
const myAct: maa.CustomActionCallback = () => true

async function main() {
    console.log('MaaFw Version:', maa.Global)
    // console.log('MaaFw Role', maa.AgentRole)

    console.log('AgentServer', maa.Server)

    maa.Server.register_custom_action('NodeServerAct', myAct)
    maa.Server.register_custom_controller('NodeServerCtl', { connect: async () => true })
    maa.Server.register_custom_recognition('NodeServerRec', myReco)

    for (const { register, expectedMessage } of [
        {
            register: () => maa.Server.register_custom_controller('NodeServerCtl', {}),
            expectedMessage: "Failed to register custom controller 'NodeServerCtl'"
        },
        {
            register: () => maa.Server.register_custom_action('NodeServerAct', myAct),
            expectedMessage: "Custom name is already registered: 'NodeServerAct'"
        },
        {
            register: () => maa.Server.register_custom_recognition('NodeServerRec', myReco),
            expectedMessage: "Custom name is already registered: 'NodeServerRec'"
        },
        {
            register: () => maa.Server.register_custom_action('NodeServerRec', myAct),
            expectedMessage: "Custom name is already registered: 'NodeServerRec'"
        },
        {
            register: () => maa.Server.register_custom_recognition('NodeServerAct', myReco),
            expectedMessage: "Custom name is already registered: 'NodeServerAct'"
        },
        {
            register: () => maa.Server.register_custom_action('', myAct),
            expectedMessage: 'Custom name must not be empty'
        },
        {
            register: () => maa.Server.register_custom_recognition('', myReco),
            expectedMessage: 'Custom name must not be empty'
        }
    ]) {
        expectRegistrationError(register, expectedMessage)
    }

    maa.Server.register_custom_recognition('NodeServerCaseSensitive', myReco)
    maa.Server.register_custom_action('nodeservercasesensitive', myAct)

    process.exit(0)
}

async function runControllerAgent(identifier: string) {
    let revision = 0
    let asyncInfo = false
    let connected = true
    let started!: () => void
    let release!: () => void
    const inputStarted = new Promise<void>(resolve => (started = resolve))
    const inputReleased = new Promise<void>(resolve => (release = resolve))
    const actor = {
        async input_text() {
            started()
            await inputReleased
            return true
        },
        connect: () => true,
        request_uuid: () => 'node-agent-device',
        get_info: () => {
            const info = JSON.stringify({ revision })
            return asyncInfo ? Promise.resolve(info) : info
        }
    }
    maa.Server.register_custom_controller('AnotherDevice', { connected: () => false })
    maa.Server.register_custom_controller('Device', actor)
    maa.Server.register_custom_action('QueryDevice', async ({ context }) => {
        const controller = context.tasker.controller!
        // Missing connected() defaults to true, but must not wait for this JS thread.
        assert.equal(controller.connected, true)
        Object.assign(actor, { connected: () => connected })
        connected = false
        assert.equal(controller.connected, false)
        connected = true
        for (revision of [1, 2]) {
            assert.equal(JSON.parse(controller.info!).revision, revision)
        }
        asyncInfo = true
        assert.throws(() => controller.info, /synchronous API cannot wait/)
        assert.equal(JSON.parse(await actor.get_info()).revision, 2)
        asyncInfo = false
        const input = controller.post_input_text('hold the device channel')
        await inputStarted
        try {
            assert.equal(JSON.parse(controller.info!).revision, 2)
        } finally {
            release()
        }
        assert.ok(await input.wait().succeeded)
        return true
    })
    assert.ok(await maa.Server.start_up(identifier))
    process.send?.('ready')
    await maa.Server.join()
    process.exit(0)
}

async function runShutdownAgent(first: string, second: string) {
    let stopped!: () => void
    const callbackFinished = new Promise<void>(resolve => { stopped = resolve })
    maa.Server.register_custom_controller('Old', {})
    maa.Server.register_custom_controller('Device', {
        input_text: async () => {
            await Promise.resolve()
            await maa.Server.shut_down()
            stopped()
            return true
        }
    })
    assert.ok(await maa.Server.start_up(first))
    process.send?.('ready')
    await Promise.all([maa.Server.join(), callbackFinished])

    maa.Server.register_custom_controller('Device', { input_text: text => text === 'second' })
    assert.ok(await maa.Server.start_up(second))
    process.send?.('restarted')
    await maa.Server.join()
    await maa.Server.shut_down()
}

if (process.argv[2] === '--controller-agent') {
    await runControllerAgent(process.argv[3])
} else if (process.argv[2] === '--shutdown-agent') {
    await runShutdownAgent(process.argv[3], process.argv[4])
} else {
    await main()
}
