// Pegasus Frontend
// Copyright (C) 2026  Giorgio Longobardo
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

#include "SecondaryScreen.h"

#include "Log.h"
#include "imggen/BlurhashProvider.h"

#ifdef Q_OS_ANDROID
#include "platform/AndroidAppIconProvider.h"
#include "platform/AndroidHelpers.h"
#endif

#include <QImage>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <QUrl>
#include <QCoreApplication>
#include <QMouseEvent>
#include <QMutex>
#include <QMutexLocker>
#include <QWindow>

#ifdef Q_OS_ANDROID
#include <jni.h>
#endif

namespace {
    QMutex g_instance_mutex;
    model::SecondaryScreen *g_instance = nullptr;
} // namespace

namespace model {

    SecondaryScreen::SecondaryScreen(QObject* parent)
            : QObject(parent)
    {
        connect(&m_frame_timer, &QTimer::timeout, this, &SecondaryScreen::pushFrame);
    }

    SecondaryScreen::~SecondaryScreen()
    {
        hide();
    }

    void SecondaryScreen::setApi(QObject* api)
    {
        Q_ASSERT(api);
        m_api = api;
        // NOTE: no setParent() here, this object is a by-value member of ApiObject
    }

    bool SecondaryScreen::available() const
    {
#ifdef Q_OS_ANDROID
        return android::has_secondary_display();
#else
        return false;
#endif
    }

    void SecondaryScreen::load(const QUrl& qml_file)
    {
        if (!available()) {
            Log::warning(LOGMSG("Secondary screen requested, but no secondary display found"));
            return;
        }
        hide();  // clean up any previous session

#ifdef Q_OS_ANDROID
        android::secondary_show();
        m_display_width = android::secondary_width();
        m_display_height = android::secondary_height();
#endif

        if (m_display_width <= 0 || m_display_height <= 0) {
            Log::warning(LOGMSG("Secondary display has invalid metrics"));
            return;
        }

        // 1. Offscreen OpenGL context
        QSurfaceFormat fmt;
        fmt.setDepthBufferSize(16);
        fmt.setStencilBufferSize(8);

        m_gl = new QOpenGLContext(this);
        m_gl->setFormat(fmt);
        if (!m_gl->create()) {
            Log::warning(LOGMSG("Secondary screen: could not create the OpenGL context"));
            hide();
            return;
        }

        m_gl_surface = new QOffscreenSurface();
        m_gl_surface->setFormat(m_gl->format());
        m_gl_surface->create();

        // 2. Render control + window (never shown)
        m_rc = new QQuickRenderControl(this);
        connect(m_rc, &QQuickRenderControl::sceneChanged, this, [this] { m_dirty = true; });
        connect(m_rc, &QQuickRenderControl::renderRequested, this, [this] { m_dirty = true; });
        m_window = new QQuickWindow(m_rc);
        m_window->setGeometry(0, 0, m_display_width, m_display_height);

        // 3. QML engine
        m_engine = new QQmlEngine(this);
        if (!m_engine->incubationController())
            m_engine->setIncubationController(m_window->incubationController());
        m_engine->addImportPath(QStringLiteral("lib/qml"));
        m_engine->addImportPath(QStringLiteral("qml"));
        m_engine->addImageProvider(QStringLiteral("blurhash"), new BlurhashProvider);
#ifdef Q_OS_ANDROID
        m_engine->addImageProvider(QStringLiteral("androidicons"), new AndroidAppIconProvider);
#endif
        connect(m_engine, &QQmlEngine::quit, this, &SecondaryScreen::hide, Qt::QueuedConnection);
        if (m_api) {
            m_engine->rootContext()->setContextProperty(QStringLiteral("api"), m_api);
            m_engine->rootContext()->setContextProperty(QStringLiteral("Api"), m_api);
        }

        // 4. Load the theme's QML
        QQmlComponent component(m_engine, qml_file);
        if (component.isError()) {
            Log::warning(LOGMSG("Secondary screen: QML load failed: %1").arg(component.errorString()));
            hide();
            return;
        }
        QObject* root_obj = component.create();
        if (!root_obj) {
            Log::warning(LOGMSG("Secondary screen: QML create failed: %1").arg(component.errorString()));
            hide();
            return;
        }
        auto* root_item = qobject_cast<QQuickItem*>(root_obj);
        if (!root_item) {
            Log::warning(LOGMSG("Secondary screen: the root QML element must be an Item"));
            delete root_obj;
            hide();
            return;
        }
        root_item->setParentItem(m_window->contentItem());
        m_root_item = root_item;
        root_item->setSize(QSizeF(m_display_width, m_display_height));

        // 5. Initialize the scene graph on the offscreen context, with an FBO target
        if (!m_gl->makeCurrent(m_gl_surface)) {
            Log::warning(LOGMSG("Secondary screen: makeCurrent failed"));
            hide();
            return;
        }
        m_rc->initialize(m_gl);
        m_fbo = new QOpenGLFramebufferObject(QSize(m_display_width, m_display_height),
                                             QOpenGLFramebufferObject::CombinedDepthStencil);
        m_window->setRenderTarget(m_fbo);
        m_gl->doneCurrent();

        {
            QMutexLocker lock(&g_instance_mutex);
            g_instance = this;
        }
        // Focus is applied after the first turn of the event loop, once the scene graph is set up
        QTimer::singleShot(0, this, [this] {
            if (!m_window || !m_root_item)
                return;
            QFocusEvent focus_in(QEvent::FocusIn);
            QCoreApplication::sendEvent(m_window, &focus_in);
            m_window->contentItem()->setFocus(true, Qt::OtherFocusReason);
            m_root_item->forceActiveFocus(Qt::OtherFocusReason);
        });

        m_active = true;
        QCoreApplication::instance()->installEventFilter(this);
        emit activeChanged();
        m_dirty = true;
        m_frame_timer.start(33);  // ~30 fps
    }

    void SecondaryScreen::pushFrame()
    {
        if (!m_active || !m_rc || !m_gl || !m_fbo)
            return;
        if (!m_dirty)
            return;
        m_dirty = false;

        if (!m_gl->makeCurrent(m_gl_surface)) {
            m_dirty = true;  // retry on the next tick
            Log::warning(LOGMSG("Secondary screen: makeCurrent failed while rendering"));
            return;
        }

        m_rc->polishItems();
        m_rc->sync();
        m_rc->render();
        m_window->resetOpenGLState();

        const QImage frame = m_fbo->toImage();
        m_gl->doneCurrent();

        if (frame.isNull()) {
            Log::warning(LOGMSG("Secondary screen: empty frame"));
            return;
        }

#ifdef Q_OS_ANDROID
        // QImage ARGB32_Premultiplied -> the byte order Android's ARGB_8888 expects (R,G,B,A)
        const QImage rgba = frame.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            if (!android::secondary_push_frame(rgba))
                m_dirty = true;  // dropped: try again on the next tick
#endif
    }

    void SecondaryScreen::hide()
    {

        m_root_item = nullptr;

        if (QCoreApplication *const app = QCoreApplication::instance())
            app->removeEventFilter(this);

        {
            QMutexLocker lock(&g_instance_mutex);
            if (g_instance == this)
                g_instance = nullptr;
        }

        m_dirty = true;

        m_frame_timer.stop();
        if (m_active) {
            m_active = false;
            emit activeChanged();
        }

        // Order matters: window (and its items) first, then the engine,
        // then the GL resources with the context current.
        delete m_window;
        m_window = nullptr;
        delete m_engine;
        m_engine = nullptr;

        if (m_gl && m_gl_surface && m_gl->makeCurrent(m_gl_surface)) {
            if (m_rc)
                m_rc->invalidate();
            delete m_fbo;
            m_fbo = nullptr;
            m_gl->doneCurrent();
        }
        delete m_fbo;       // no-op if already deleted above
        m_fbo = nullptr;
        delete m_rc;
        m_rc = nullptr;
        delete m_gl_surface;
        m_gl_surface = nullptr;
        delete m_gl;
        m_gl = nullptr;

#ifdef Q_OS_ANDROID
        android::secondary_hide();
#endif
    }

    void SecondaryScreen::setGame(QObject *game) {
        if (m_game == game)
            return;

        if (m_game)
            disconnect(m_game, nullptr, this, nullptr);

        m_game = game;

        // If the game is destroyed (eg. the game list was reloaded), the QPointer
        // turns null by itself; just let the QML know and redraw
        if (m_game) {
            connect(m_game, &QObject::destroyed, this, [this] {
                emit gameChanged();
                m_dirty = true;
            });
        }

        emit gameChanged();
        m_dirty = true;
    }

    void SecondaryScreen::postTouch(int action, float x, float y) {
        QMutexLocker lock(&g_instance_mutex);
        SecondaryScreen *const self = g_instance;
        if (!self)
            return;

        // The mutex is held until the event is queued; hide() clears g_instance
        // under the same mutex, so `self` can't be deleted in between.
        QMetaObject::invokeMethod(self, [self, action, x, y] {
            self->injectTouch(action, x, y);
        }, Qt::QueuedConnection);
    }

    void SecondaryScreen::injectTouch(int action, float x, float y) {
        if (!m_active || !m_window)
            return;

        QEvent::Type type;
        Qt::MouseButton button = Qt::LeftButton;
        Qt::MouseButtons buttons = Qt::LeftButton;
        switch (action) {
            case 0:
                type = QEvent::MouseButtonPress;
                break;
            case 1:
                type = QEvent::MouseMove;
                button = Qt::NoButton;
                break;
            default:
                type = QEvent::MouseButtonRelease;
                buttons = Qt::NoButton;
                break;
        }

        const QPointF pos(x, y);
        QMouseEvent event(type, pos, pos, pos, button, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(m_window, &event);
    }

    bool SecondaryScreen::eventFilter(QObject *watched, QEvent *event) {
        if (!m_active || !m_window || watched == m_window)
            return false;
        if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
            return false;

        ++m_keys_seen;   // TEMP
        const char *const last = watched->metaObject()->className();   // TEMP

        // only the window-level delivery: items receive the same event again afterwards
        if (!qobject_cast<QWindow *>(watched)) {
            m_debug_keys = QStringLiteral("seen=%1 win=%2 fwd=%3 last=%4 (not a window)")
                    .arg(m_keys_seen).arg(m_keys_win).arg(m_keys_fwd).arg(
                    QString::fromLatin1(last));
            emit debugKeysChanged();
            return false;
        }
        ++m_keys_win;   // TEMP

        // inclusive: send a copy to the secondary window, the original goes on to the main one
        QKeyEvent copy(*static_cast<QKeyEvent *>(event));
        QString focus_desc = QStringLiteral("none");
        if (QQuickItem *const focus_item = m_window->activeFocusItem()) {
            focus_desc = QString::fromLatin1(focus_item->metaObject()->className());
            QCoreApplication::sendEvent(m_window, &copy);
            ++m_keys_fwd;
        } else if (m_root_item) {
            QCoreApplication::sendEvent(m_root_item, &copy);   // fallback: no active focus item
            ++m_keys_fwd;
        }

        m_debug_keys = QStringLiteral("seen=%1 win=%2 fwd=%3 last=%4 focus=%5")
                .arg(m_keys_seen).arg(m_keys_win).arg(m_keys_fwd)
                .arg(QString::fromLatin1(last), focus_desc);   // TEMP
        emit debugKeysChanged();   // TEMP
        return false;
    }

} // namespace model

#ifdef Q_OS_ANDROID
extern "C" JNIEXPORT void JNICALL
Java_org_pegasus_1frontend_android_DualScreen_nativeTouch(JNIEnv*, jclass, jint action, jfloat x, jfloat y)
{
    model::SecondaryScreen::postTouch(action, x, y);
}
#endif