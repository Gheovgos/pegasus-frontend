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

#include <QBuffer>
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
        connect(m_engine, &QQmlEngine::quit, this, &SecondaryScreen::hide);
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

        m_active = true;
        emit activeChanged();
        m_frame_timer.start(100);  // ~10 fps
    }

    void SecondaryScreen::pushFrame()
    {
        if (!m_active || !m_rc || !m_gl || !m_fbo)
            return;

        if (!m_gl->makeCurrent(m_gl_surface)) {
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

        QByteArray png_data;
        QBuffer buffer(&png_data);
        buffer.open(QIODevice::WriteOnly);
        frame.save(&buffer, "PNG");

#ifdef Q_OS_ANDROID
        android::secondary_show_image(png_data);
#endif
    }

    void SecondaryScreen::hide()
    {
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

} // namespace model