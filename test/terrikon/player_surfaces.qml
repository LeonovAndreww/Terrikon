import QtQuick
import "../../modules/gui/qt/style/qml" as Skin

Item {
    id: scene
    width: 852
    height: 460
    required property bool bright
    required property string preset
    // Built-in styles by id, read from their JSON files by the test.
    required property var styles
    property real panelLevel: 0.8
    property real overlayLevel: 0.9

    Skin.PlayerSurfaceTokens {
        id: surfaceValues
        objectName: "surfaceTokens"
        scale: 1.25
        style: scene.styles[scene.preset]
        panelOpacity: scene.panelLevel
        overlayOpacity: scene.overlayLevel
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: scene.bright ? "#e3e4ef" : "#162438" }
            GradientStop { position: 0.50; color: scene.bright ? "#f4d393" : "#4a3441" }
            GradientStop { position: 1; color: scene.bright ? "#a8d8db" : "#25243a" }
        }
    }

    Repeater {
        model: 7
        delegate: Rectangle {
            required property int index
            width: 130
            height: 350
            x: -28 + index * 151
            y: 93
            rotation: 12
            radius: 19
            color: [ "#726994", "#cf693b", "#547986", "#a68579", "#637856", "#7c617e", "#5b6878" ][index]
            opacity: scene.bright ? 0.68 : 0.44
        }
    }

    Text {
        x: 28; y: 24
        color: scene.bright ? "#181a23" : "#fafafa"
        text: "Terrikon • Player surfaces"
        font.pixelSize: 27
        font.weight: Font.DemiBold
    }
    Text {
        x: 29; y: 64
        color: scene.bright ? "#282c39" : "#d9dee8"
        text: (scene.preset === "mono" ? "Mono preset" : "Token fixture")
              + (scene.bright ? " • Bright frame" : " • Dark frame")
        font.pixelSize: 15
    }

    Skin.PlayerSurface {
        objectName: "floatingPanel"
        tokens: surfaceValues
        x: 28; y: 125; width: 249; height: 239
        Column {
            x: 18; y: 18; spacing: 16
            Text { text: "Audio"; color: surfaceValues.overlayText; font.pixelSize: 22 }
            Text { text: "Track 1     •     Stereo"; color: surfaceValues.overlayText; font.pixelSize: 15 }
            Text { text: "Track 2     •     Commentary"; color: surfaceValues.overlayText; font.pixelSize: 15 }
        }
    }

    Skin.PlayerSurface {
        objectName: "compactPanel"
        tokens: surfaceValues
        role: Skin.PlayerSurface.CompactPanel
        x: 301; y: 125; width: 249; height: 239
        Column {
            x: 18; y: 18; spacing: 16
            Text { text: "Compact panel"; color: surfaceValues.overlayText; font.pixelSize: 22 }
            Text { text: "A tighter corner"; color: surfaceValues.overlayText; font.pixelSize: 15 }
        }
    }

    Skin.PlayerSurface {
        objectName: "editingSheet"
        tokens: surfaceValues
        role: Skin.PlayerSurface.EditingSheet
        sheetBase: scene.bright ? "#f7f7f8" : "#242930"
        x: 574; y: 125; width: 249; height: 239
    }
    Text {
        x: 592; y: 143
        text: "Editing sheet"
        color: scene.bright ? "#17191f" : "#fdfdfd"
        font.pixelSize: 22
    }

    Rectangle {
        objectName: "noticeSample"
        x: 28; y: 392; width: 148; height: 38
        radius: height / 2
        color: surfaceValues.noticeFill
        Text { anchors.centerIn: parent; text: "Playback notice"; color: surfaceValues.overlayText; font.pixelSize: 14 }
    }
    Rectangle {
        x: 192; y: 392; width: 148; height: 38
        radius: height / 2
        color: surfaceValues.gestureFill
        Text { anchors.centerIn: parent; text: "+10 s"; color: surfaceValues.overlayText; font.pixelSize: 14 }
    }
}
