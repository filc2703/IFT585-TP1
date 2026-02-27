#include "LinkLayer.h"
#include "../NetworkDriver.h"

#include "../../../General/Configuration.h"
#include "../../../General/Logger.h"

#include <iostream>
#include <functional>
#include <map>


LinkLayer::LinkLayer(NetworkDriver* driver, const Configuration& config)
    : m_driver(driver)
    , m_address(config)
    , m_receivingQueue(config.get(Configuration::LINK_LAYER_RECEIVING_BUFFER_SIZE))
    , m_sendingQueue(config.get(Configuration::LINK_LAYER_SENDING_BUFFER_SIZE))
    , m_maximumBufferedFrameCount(config.get(Configuration::LINK_LAYER_MAXIMUM_BUFFERED_FRAME))
    , m_transmissionTimeout(config.get(Configuration::LINK_LAYER_TIMEOUT))
    , m_executeReceiving(false)
    , m_executeSending(false)
{
    m_maximumSequence = m_maximumBufferedFrameCount * 2 - 1;
    m_ackTimeout = m_transmissionTimeout / 4;
    m_timers = std::make_unique<Timer>();

    // Initialisation de l'etat de la fenetre d'envoi
    m_ackExpected = 0;
    m_nextFrameToSend = 0;
    m_nBuffered = 0;
    m_nextAckToSend = 0;

    m_outBuffer.resize(m_maximumBufferedFrameCount);
    m_outTimers.assign(m_maximumBufferedFrameCount, Timer::InvalidTimerID);

    // Initialisation de l'etat de la fenetre de reception
    m_frameExpected = 0;
    m_tooFar = m_maximumBufferedFrameCount; // Fenetre [0, W)
    m_arrived.assign(m_maximumBufferedFrameCount, false);
    m_inBuffer.resize(m_maximumBufferedFrameCount);

    m_nakSent = false;
    m_ackTimerID = Timer::InvalidTimerID;
}

LinkLayer::~LinkLayer()
{
    stop();
    m_driver = nullptr;
}

const MACAddress& LinkLayer::getMACAddress() const
{
    return m_address;
}

// Demarre les fils d'execution pour l'envoi et la reception des trames
void LinkLayer::start()
{
    stop();

    m_timers->start();

    m_executeReceiving = true;
    m_receiverThread = std::thread(&LinkLayer::receiverCallback, this);

    m_executeSending = true;
    m_senderThread = std::thread(&LinkLayer::senderCallback, this);
}

// Arrete les fils d'execution pour l'envoi et la reception des trames
void LinkLayer::stop()
{
    m_timers->stop();

    m_executeReceiving = false;
    if (m_receiverThread.joinable())
    {
        m_receiverThread.join();
    }

    m_executeSending = false;
    if (m_senderThread.joinable())
    {
        m_senderThread.join();
    }
}

// Indique vrai si on peut envoyer des donnees dans le buffer de sortie, faux si le buffer est plein
bool LinkLayer::canSendData(const Frame& data) const
{
    return m_sendingQueue.canWrite<Frame>(data);
}

// Indique vrai si des donnees sont disponibles dans le buffer d'entree, faux s'il n'y a rien
bool LinkLayer::dataReceived() const
{
    return m_receivingQueue.canRead<Frame>();
}

// Indique vrai s'il y a des donnees dans le buffer de sortie
bool LinkLayer::dataReady() const
{
    return m_sendingQueue.canRead<Frame>();
}

// Recupere la prochaine donnee du buffer de sortie
Frame LinkLayer::getNextData()
{
    return m_sendingQueue.pop<Frame>();
}

// Envoit une trame dans le buffer de sortie
// Cette fonction retourne faux si la trame n'a pas ete envoyee. Ce cas arrive seulement si le programme veut se terminer.
// Fait de l'attente active jusqu'a ce qu'il puisse envoyer la trame sinon.
bool LinkLayer::sendFrame(const Frame& frame)
{
    while (m_executeSending)
    {
        if (canSendData(frame))
        {
            //Logger log(std::cout);
            //if (frame.Size == FrameType::NAK)
            //{
            //    log << frame.Source << " : Sending NAK  to " << frame.Destination << " : " << frame.Ack << std::endl;
            //}
            //else if (frame.Size == FrameType::ACK)
            //{
            //    log << frame.Source << " : Sending ACK  to " << frame.Destination << " : " << frame.Ack << std::endl;
            //}
            //else
            //{
            //    log << frame.Source << " : Sending DATA to " << frame.Destination << " : " << frame.NumberSeq << std::endl;
            //}
            m_sendingQueue.push(frame);
            return true;
        }
    }
    return false;
}

// Recupere le prochain evenement de communication a gerer pour l'envoi de donnees
LinkLayer::Event LinkLayer::getNextSendingEvent()
{
    std::lock_guard<std::mutex> lock(m_sendEventMutex);
    if (m_sendingEventQueue.size() > 0)
    {
        Event ev = m_sendingEventQueue.front();
        m_sendingEventQueue.pop();
        return ev;
    }
    return Event::Invalid();
}

// Recupere le prochain evenement de communication a gerer pour la reception de donnees
LinkLayer::Event LinkLayer::getNextReceivingEvent()
{
    std::lock_guard<std::mutex> lock(m_receiveEventMutex);
    if (m_receivingEventQueue.size() > 0)
    {
        Event ev = m_receivingEventQueue.front();
        m_receivingEventQueue.pop();
        return ev;
    }
    return Event::Invalid();
}

// Indique si la valeur est comprise entre first et last de facon circulaire
bool LinkLayer::between(NumberSequence value, NumberSequence first, NumberSequence last) const
{
    // Value is between first and last, circular style
    return ((first <= value) && (value < last)) || ((last < first) && (first <= value)) || ((value < last) && (last < first));
}

// Incremente un numero de sequence en arithmetique circulaire
NumberSequence LinkLayer::inc(NumberSequence value) const
{
    return static_cast<NumberSequence>((value + 1u) % (m_maximumSequence + 1u));
}

// Decremente un numero de sequence en arithmetique circulaire
NumberSequence LinkLayer::dec(NumberSequence value) const
{
    return (value == 0u) ? m_maximumSequence : static_cast<NumberSequence>(value - 1u);
}

// Envoit un evenement de communication pour indiquer a l'envoi d'envoyer un ACK
// L'evenement contiendra l'adresse a qui il faut envoyer un ACK et le numero du ACK
void LinkLayer::sendAck(const MACAddress& to, NumberSequence ackNumber)
{
    Event ev = Event::Invalid();
    ev.Type = EventType::SEND_ACK_REQUEST;
    ev.Number = ackNumber;
    ev.Address = to;
    std::lock_guard<std::mutex> lock(m_sendEventMutex);
    m_sendingEventQueue.push(ev);
}

// Envoit un evenement de communication pour indiquer a l'envoi d'envoyer un NAK
// L'evenement contiendra l'adresse a qui il faut envoyer un ACK et le numero du NAK
void LinkLayer::sendNak(const MACAddress& to, NumberSequence nakNumber)
{
    Event ev = Event::Invalid();
    ev.Type = EventType::SEND_NAK_REQUEST;
    ev.Number = nakNumber;
    ev.Address = to;
    std::lock_guard<std::mutex> lock(m_sendEventMutex);
    m_sendingEventQueue.push(ev);
}

// Envoit un evenement de communication pour indiquer a l'envoi qu'on a recu une trame avec potentiellement un ACK (piggybacking)
// L'evenement contiendra l'adresse d'ou provient l'information, le numero du ACK et le prochain ACK qu'on devrait nous-meme envoyer (pour le piggybacking)
void LinkLayer::notifyACK(const Frame& frame, NumberSequence piggybackAck)
{
    Event ev = Event::Invalid();
    ev.Type = EventType::ACK_RECEIVED;
    ev.Number = frame.Ack;
    ev.Address = frame.Source;
    ev.Next = piggybackAck;
    std::lock_guard<std::mutex> lock(m_sendEventMutex);
    m_sendingEventQueue.push(ev);
}

// Envoit un evenement de communication pour indiquer a l'envoi qu'on a recu un NAK
// L'evenement contiendra l'adresse d'ou provient l'information et le numero du NAK
void LinkLayer::notifyNAK(const Frame& frame)
{
    Event ev = Event::Invalid();
    ev.Type = EventType::NAK_RECEIVED;
    ev.Number = frame.Ack;
    ev.Address = frame.Source;
    std::lock_guard<std::mutex> lock(m_sendEventMutex);
    m_sendingEventQueue.push(ev);
}

// Envoit un evenement de communication pour indiquer au recepteur qu'on a atteint un timeout pour un ACK
// L'evenement contiendra le numero du Timer qui est arrive a echeance et le numero de la trame associe au Timer
void LinkLayer::ackTimeout(size_t timerID, NumberSequence numberData)
{
    Event ev;
    ev.Type = EventType::ACK_TIMEOUT;
    ev.Number = numberData;
    ev.TimerID = timerID;
    std::lock_guard<std::mutex> guard(m_receiveEventMutex);
    m_receivingEventQueue.push(ev);
}

// Envoit un evenement de communication pour indiquer a l'envoi qu'on n'a aps recu de reponse a un envoit et qu'il faut reenvoyer la trame
// L'evenement contiendra le numero de la trame et le numero du Timer qui est arrive a echeance
void LinkLayer::transmissionTimeout(size_t timerID, NumberSequence numberData)
{
    Event ev;
    ev.Type = EventType::SEND_TIMEOUT;
    ev.Number = numberData;
    ev.TimerID = timerID;
    std::lock_guard<std::mutex> guard(m_sendEventMutex);
    m_sendingEventQueue.push(ev);
}


// Demarre un nouveau Timer d'attente pour l'envoi a nouveau d'une trame
// La methode retourne le numero du Timer qui vient d'etre demarre. Cette valeur doit etre garder pour pouvoir retrouver quel evenement y sera associe lorsque
// le timer arrivera a echeance
size_t LinkLayer::startTimeoutTimer(NumberSequence numberData)
{
    return m_timers->addTimer(m_transmissionTimeout, std::bind(&LinkLayer::transmissionTimeout, this, std::placeholders::_1, std::placeholders::_2), numberData);
}

// Demarre un nouveau Timer pour l'envoi d'un ACK, pour garantir un niveau de service minimal dans une communication unidirectionnelle
// Retourne le numero du Timer qui vient d'etre demarre. La methode prend en parametre le numero actuel du Timer de ACK afin de le redemarrer s'il existe encore
size_t LinkLayer::startAckTimer(size_t existingTimerID, NumberSequence ackNumber)
{
    if (!m_timers->restartTimer(existingTimerID, ackNumber))
    {
        return m_timers->addTimer(m_ackTimeout, std::bind(&LinkLayer::ackTimeout, this, std::placeholders::_1, std::placeholders::_2), ackNumber);
    }
    return existingTimerID;
}

// Envoit un evenement de communication pour indiquer a la fonction de reception qu'une ACK vient d'etre envoyer (en piggybacking) et 
// qu'on n'a pas besoin d'envoyer le ACK en attente
void LinkLayer::notifyStopAckTimers(const MACAddress& to)
{
    Event ev;
    ev.Type = EventType::STOP_ACK_TIMER_REQUEST;
    ev.Address = to;
    std::lock_guard<std::mutex> guard(m_receiveEventMutex);
    m_receivingEventQueue.push(ev);
}

// Arrete le Timer de ACK avec le TimerID specifie
void LinkLayer::stopAckTimer(size_t timerID)
{
    m_timers->removeTimer(timerID);
}

// Indique s'il y a assez de place dans le buffer de reception pour recevoir des donnees de la couche physique
bool LinkLayer::canReceiveDataFromPhysicalLayer(const Frame& data) const
{
    return m_receivingQueue.canWrite<Frame>(data);
}

// Recoit des donnees de la couche physique
void LinkLayer::receiveData(Frame data)
{
    // Si la couche est pleine, la trame est perdue. Elle devra etre envoye a nouveau par l'emetteur
    if (canReceiveDataFromPhysicalLayer(data))
    {
        // Est-ce que la trame re�ue est pour nous?
        if (data.Destination == m_address || data.Destination.isMulticast())
        {
            m_receivingQueue.push(data);
        }
    }
}

// Fonction qui retourne l'adresse MAC du destinataire d'un packet particulier de la couche Reseau.
// Dans la realite, cette fonction ferait un lookup dans une table a partir des adresses IP pour recupere les addresse MAC.
// Ici, on utilise directement seulement les adresse MAC.
MACAddress LinkLayer::arp(const Packet& packet) const
{
    return packet.Destination;
}

// Fonction qui fait l'envoi des trames et qui gere la fenetre d'envoi
void LinkLayer::senderCallback()
{
    while (m_executeSending)
    {
        // 1) Traiter les evenements d'envoi en attente
        Event ev = getNextSendingEvent();
        if (ev.Type != EventType::INVALID)
        {
            switch (ev.Type)
            {
            case EventType::SEND_ACK_REQUEST:
                {
                    // Envoi d'un ACK seul
                    Frame ackFrame;
                    ackFrame.Destination = ev.Address;
                    ackFrame.Source = m_address;
                    ackFrame.Ack = static_cast<NumberSequence>(ev.Number);
                    ackFrame.NumberSeq = 0;
                    ackFrame.Size = static_cast<uint32_t>(FrameType::ACK);
                    // Donnees vides
                    sendFrame(ackFrame);
                    break;
                }

            case EventType::SEND_NAK_REQUEST:
                {
                    // Envoi d'un NAK seul
                    Frame nakFrame;
                    nakFrame.Destination = ev.Address;
                    nakFrame.Source = m_address;
                    nakFrame.Ack = static_cast<NumberSequence>(ev.Number);
                    nakFrame.NumberSeq = 0;
                    nakFrame.Size = static_cast<uint32_t>(FrameType::NAK);
                    sendFrame(nakFrame);
                    break;
                }

            case EventType::ACK_RECEIVED:
                {
                    // ACK recu pour les trames deja envoyees
                    NumberSequence ackNo = static_cast<NumberSequence>(ev.Number);

                    // Met a jour le prochain ACK a piggybacker
                    m_nextAckToSend = static_cast<NumberSequence>(ev.Next);

                    // Fait avancer la fenetre tant que l'ACK est dans la fenetre courante
                    if (m_nBuffered > 0 && between(ackNo, m_ackExpected, m_nextFrameToSend))
                    {
                        while (m_ackExpected != inc(ackNo))
                        {
                            size_t idx = m_ackExpected % m_maximumBufferedFrameCount;

                            if (m_outTimers[idx] != Timer::InvalidTimerID)
                            {
                                m_timers->removeTimer(m_outTimers[idx]);
                                m_outTimers[idx] = Timer::InvalidTimerID;
                            }

                            m_nBuffered--;
                            m_ackExpected = inc(m_ackExpected);
                        }

                        /*
                        // ackNo reconnait toutes les trames jusqu'a ackNo inclusivement
                        while (m_nBuffered > 0 && between(m_ackExpected, m_ackExpected, ackNo) )
                        {
                            size_t idx = m_ackExpected % m_maximumBufferedFrameCount;
                            if (m_outTimers[idx] != Timer::InvalidTimerID)
                            {
                                m_timers->removeTimer(m_outTimers[idx]);
                                m_outTimers[idx] = Timer::InvalidTimerID;
                            }

                            m_nBuffered--;
                            m_ackExpected = inc(m_ackExpected);

                            if (m_ackExpected == inc(ackNo))
                            {
                                break;
                            }
                        }
                        */
                    }
                    break;
                }

            case EventType::NAK_RECEIVED:
                {
                    // Redemande de retransmission d'une trame specifique
                    NumberSequence nakNo = static_cast<NumberSequence>(ev.Number);
                    if (m_nBuffered > 0 &&
                        between(nakNo, m_ackExpected, m_nextFrameToSend))
                    {
                        size_t idx = nakNo % m_maximumBufferedFrameCount;
                        Frame& frame = m_outBuffer[idx];

                        // Redemarre le minuteur pour cette trame
                        if (m_outTimers[idx] != Timer::InvalidTimerID)
                        {
                            m_timers->removeTimer(m_outTimers[idx]);
                        }
                        m_outTimers[idx] = startTimeoutTimer(nakNo);

                        sendFrame(frame);
                    }
                    break;
                }

            case EventType::SEND_TIMEOUT:
                {
                    // Timeout pour la retransmission d'une trame
                    NumberSequence seq = static_cast<NumberSequence>(ev.Number);
                    if (m_nBuffered > 0 &&
                        between(seq, m_ackExpected, m_nextFrameToSend))
                    {
                        size_t idx = seq % m_maximumBufferedFrameCount;
                        Frame& frame = m_outBuffer[idx];

                        // Redemarre le minuteur
                        m_outTimers[idx] = startTimeoutTimer(seq);
                        sendFrame(frame);
                    }
                    break;
                }

            default:
                break;
            }

            // Retour au debut de la boucle apres traitement d'un evenement
            continue;
        }

        // 2) Aucun evenement : tenter d'envoyer une nouvelle trame si la fenetre n'est pas pleine
        if (m_driver->getNetworkLayer().dataReady() &&
            m_nBuffered < m_maximumBufferedFrameCount)
        {
            Packet packet = m_driver->getNetworkLayer().getNextData();

            // Dans ce simulateur, on ne gere qu'un pair principal a la fois
            if (m_nBuffered == 0)
            {
                m_peerAddress = arp(packet);
            }

            Frame frame;
            frame.Destination = arp(packet);
            frame.Source = m_address;
            frame.NumberSeq = m_nextFrameToSend;
            frame.Ack = m_nextAckToSend; // Piggyback eventuel
            frame.Data = Buffering::pack<Packet>(packet);
            frame.Size = static_cast<uint32_t>(frame.Data.size()); // Trame de donnees

            size_t idx = frame.NumberSeq % m_maximumBufferedFrameCount;
            m_outBuffer[idx] = frame;

            // Demarre le minuteur de retransmission pour cette trame
            m_outTimers[idx] = startTimeoutTimer(frame.NumberSeq);

            if (!sendFrame(frame))
            {
                // Le simulateur veut s'arreter
                return;
            }

            ++m_nBuffered;
            m_nextFrameToSend = inc(m_nextFrameToSend);

            // On vient de piggybacker un ACK, on peut annuler un ACK seul en attente
            notifyStopAckTimers(m_peerAddress);
        }
    }
}

// Fonction qui s'occupe de la reception des trames
void LinkLayer::receiverCallback()
{
    while (m_executeReceiving)
    {
        // 1) Traiter les evenements de reception (ACK timeout, arret de timer, ...)
        Event ev = getNextReceivingEvent();
        if (ev.Type != EventType::INVALID)
        {
            switch (ev.Type)
            {
            case EventType::ACK_TIMEOUT:
                {
                    // Aucun piggyback possible, on doit envoyer un ACK seul
                    NumberSequence ackNo = static_cast<NumberSequence>(ev.Number);
                    if (m_ackTimerID != Timer::InvalidTimerID && ev.TimerID == m_ackTimerID)
                    {
                        sendAck(m_peerAddress, ackNo);
                        m_ackTimerID = Timer::InvalidTimerID;
                    }
                    break;
                }

            case EventType::STOP_ACK_TIMER_REQUEST:
                {
                    // Le thread d'envoi a piggybacke un ACK, on peut annuler le timer
                    if (m_ackTimerID != Timer::InvalidTimerID)
                    {
                        stopAckTimer(m_ackTimerID);
                        m_ackTimerID = Timer::InvalidTimerID;
                    }
                    break;
                }

            default:
                break;
            }

            continue;
        }

        // 2) Aucun evenement : verifier s'il y a une trame recue de la couche liaison basse
        if (!m_receivingQueue.canRead<Frame>())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }

        Frame frame = m_receivingQueue.pop<Frame>();

        // Toujours memoriser l'adresse du pair (important pour ACK_TIMEOUT)
        m_peerAddress = frame.Source;

        /*
        // Premiere trame entrante : memorise l'adresse du pair
        if (m_nBuffered == 0 && m_frameExpected == 0)
        {
            m_peerAddress = frame.Source;
        }
        */

        // Trame ACK seule
        if (frame.Size == static_cast<uint32_t>(FrameType::ACK))
        {
            // Informe le thread d'envoi de l'ACK recu
            NumberSequence ackNo = static_cast<NumberSequence>(frame.Ack);
            NumberSequence piggybackAck = dec(m_frameExpected);
            notifyACK(frame, piggybackAck);
            continue;
        }

        // Trame NAK seule
        if (frame.Size == static_cast<uint32_t>(FrameType::NAK))
        {
            notifyNAK(frame);
            continue;
        }

        // Trame de donnees : traiter la partie ACK (piggyback) d'abord
        {
            NumberSequence piggybackAck = dec(m_frameExpected);
            notifyACK(frame, piggybackAck);
        }

        NumberSequence seq = frame.NumberSeq;

        // Verifier si la trame est dans la fenetre de reception [frameExpected, tooFar)
        if (between(seq, m_frameExpected, m_tooFar))
        {
            size_t idx = seq % m_maximumBufferedFrameCount;
            if (!m_arrived[idx])
            {
                m_arrived[idx] = true;
                m_inBuffer[idx] = frame;
            }

            if (seq == m_frameExpected)
            {
                // Livrer toutes les trames consecutives a la couche reseau
                for (;;)
                {
                    size_t deliverIdx = m_frameExpected % m_maximumBufferedFrameCount;
                    if (!m_arrived[deliverIdx])
                    {
                        break;
                    }

                    Packet p = Buffering::unpack<Packet>(m_inBuffer[deliverIdx].Data);
                    m_driver->getNetworkLayer().receiveData(p);

                    m_arrived[deliverIdx] = false;
                    m_frameExpected = inc(m_frameExpected);
                    m_tooFar = inc(m_tooFar);
                }

                m_nakSent = false;
            }
            else if (!m_nakSent)
            {
                // Trame hors ordre, on signale un trou avec un NAK
                sendNak(frame.Source, m_frameExpected);
                m_nakSent = true;
            }

            // Demarre / redemarre le minuteur pour l'envoi d'un ACK positif
            NumberSequence ackNo = dec(m_frameExpected);
            m_ackTimerID = startAckTimer(m_ackTimerID, ackNo);
        }
        else
        {
            // Trame hors fenetre : ignorer les donnees, mais l'ACK piggybacke a deja ete notifie plus haut
        }
    }
}
