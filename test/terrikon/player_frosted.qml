import QtQuick
import "../../modules/gui/qt/style/qml" as Skin

Item {
    id: scene
    width: 720
    height: 420
    property bool bright: true
    property bool hasBackdrop: true
    property bool whiteBackdrop: false
    property real sceneShift: 0
    property string testPreset: "frosted"
    // Built-in styles by id, read from their JSON files by the test.
    required property var styles
    property real testTransparency: 1
    property bool refractionTarget: false
    readonly property var materialNames: ({ classic: "Classic", frosted: "Frosted", fluid: "Fluid", layered: "Layered", graphite: "Graphite Glass" })

    Skin.PlayerSurfaceTokens {
        id: surfaceTokens
        scale: 1.3
        panelOpacity: 0.8
        overlayOpacity: 0.9
        style: scene.styles[scene.testPreset]
        transparency: scene.testTransparency
    }

    Item {
        id: background
        x: scene.sceneShift
        width: scene.width
        height: scene.height
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: scene.bright ? "#de977b" : "#543354" }
                GradientStop { position: 0.54; color: scene.bright ? "#d8b780" : "#31566c" }
                GradientStop { position: 1; color: scene.bright ? "#8ccedd" : "#263e3e" }
            }
        }
        Rectangle {
            x: 325; y: 96; width: 295; height: 220; radius: 85; rotation: -14
            color: scene.bright ? "#a4b7da" : "#41496a"
        }
        Rectangle {
            anchors.fill: parent
            color: "black"
            visible: scene.refractionTarget
            Rectangle { x: 37; width: parent.width - x; height: parent.height; color: "white" }
        }
        Rectangle {
            anchors.fill: parent
            color: "white"
            visible: scene.whiteBackdrop
        }
    }

    ShaderEffectSource {
        id: frame
        sourceItem: scene.hasBackdrop ? background : null
        textureSize: Qt.size(240, 140)
        visible: false
        smooth: true
    }

    Text {
        x: 30; y: 26
        color: scene.bright ? "#1a212d" : "#f4f4f6"
        text: "Terrikon • " + scene.materialNames[scene.testPreset]
        font.pixelSize: 28
        font.weight: Font.DemiBold
    }

    Text {
        x: 31; y: 68
        color: scene.bright ? "#232a38" : "#e7e8ed"
        text: (scene.hasBackdrop ? "Shared texture • " : "Opaque fallback • ") + (scene.bright ? "Bright scene" : "Dark scene")
        font.pixelSize: 15
    }

    Item {
        id: panelHost
        objectName: "panelHost"
        x: 30; y: 110
        Skin.PlayerSurface {
            objectName: "frostedPanel"
            tokens: surfaceTokens
            backdrop: frame
            width: 310; height: 224
            Column {
                x: 20; y: 20; spacing: 17
                Text { text: "Audio"; color: "#fff"; font.pixelSize: 22 }
                Text { text: "Track 1  •  Stereo"; color: "#fff"; font.pixelSize: 16 }
                Text { text: "Track 2  •  Commentary"; color: "#fff"; font.pixelSize: 16 }
            }
        }
    }

    Skin.PlayerSurface {
        tokens: surfaceTokens
        backdrop: frame
        role: Skin.PlayerSurface.CompactPanel
        x: 360; y: 110; width: 330; height: 224
        Column {
            x: 20; y: 20; spacing: 17
            Text { text: "Playback"; color: "#fff"; font.pixelSize: 22 }
            Text { text: "Aspect ratio  •  Original"; color: "#fff"; font.pixelSize: 16 }
        }
    }
}
