#ifndef _COMPUTER_DRIVER_LAYER_LINK_LAYER_H_
#define _COMPUTER_DRIVER_LAYER_LINK_LAYER_H_

#include "DataType.h"
#include "../../../DataStructures/CircularQueue.h"
#include "../../../DataStructures/DataBuffer.h"
#include "../../../DataStructures/MACAddress.h"
#include "../../../General/Timer.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <queue>
#include <mutex>
#include <thread>
#include <vector>

class Configuration;
class NetworkDriver;

class LinkLayer
{
private:
    enum class EventType
    {
        INVALID, // Un evenement invalide
        ACK_TIMEOUT, // On doit envoyer un ack, parce qu'on n'a pas fait de piggybacking
        SEND_TIMEOUT, // On n'a pas recu de reponse du receveur, on doit reenvoyer la trame
        ACK_RECEIVED, // On a recu un ACK
        NAK_RECEIVED, // On a recu un NAK
        SEND_ACK_REQUEST, // On doit envoyer ce ACK
        SEND_NAK_REQUEST, // On doit envoyer ce NAK
        STOP_ACK_TIMER_REQUEST, // On veut arreter les timers de ACK pour une adresse particuliere
    };

    struct Event
    {
        EventType Type = EventType::INVALID;
        size_t Number = 0;
        size_t TimerID = 0;
        MACAddress Address;
        NumberSequence Next = 0;

        static Event Invalid()
        {
            return Event();
        }
    };

    NetworkDriver* m_driver;
    std::unique_ptr<Timer> m_timers;

    MACAddress m_address;

    NumberSequence m_maximumSequence;
    NumberSequence m_maximumBufferedFrameCount;
    
    std::chrono::milliseconds m_transmissionTimeout;
    std::chrono::milliseconds m_ackTimeout;
    std::queue<Event> m_receivingEventQueue;
    std::queue<Event> m_sendingEventQueue;

    CircularQueue m_sendingQueue;
    CircularQueue m_receivingQueue;

    std::atomic<bool> m_executeReceiving;
    std::atomic<bool> m_executeSending;

    std::mutex m_mutex;
    std::mutex m_receiveEventMutex;
    std::mutex m_sendEventMutex;

    std::thread m_senderThread;
    std::thread m_receiverThread;

    // Etat d'envoi (fenetre) pour le protocole a reprises multiples
    NumberSequence m_ackExpected = 0;        // Premiere trame non acquittee
    NumberSequence m_nextFrameToSend = 0;    // Prochaine trame a envoyer
    NumberSequence m_nBuffered = 0;          // Nombre de trames dans la fenetre

    std::vector<Frame> m_outBuffer;          // Tampon circulaire des trames envoyees
    std::vector<size_t> m_outTimers;         // Minuteurs de retransmission par trame

    // Numero d'ACK a piggybacker dans les prochaines trames sortantes
    NumberSequence m_nextAckToSend = 0;

    // Etat de reception (fenetre) pour le protocole a reprises multiples
    NumberSequence m_frameExpected = 0;      // Prochaine trame attendue
    NumberSequence m_tooFar = 0;             // Bord superieur de la fenetre de reception
    std::vector<bool> m_arrived;             // Indique quelles trames ont ete recues
    std::vector<Frame> m_inBuffer;           // Tampon circulaire des trames recues

    bool m_nakSent = false;                  // Est-ce qu'un NAK est deja en attente
    size_t m_ackTimerID = Timer::InvalidTimerID; // Minuteur pour l'envoi d'un ACK seul

    // Adresse MAC du pair principal (scenario simple a un destinataire a la fois)
    MACAddress m_peerAddress;

    void receiverCallback();
    void senderCallback();

    bool canSendData(const Frame& data) const;
    bool between(NumberSequence value, NumberSequence first, NumberSequence last) const;

    // Utilitaires pour l'arithmetique circulaire sur les numeros de sequence
    NumberSequence inc(NumberSequence value) const;
    NumberSequence dec(NumberSequence value) const;

    void sendAck(const MACAddress& to, NumberSequence ackNumber);
    void sendNak(const MACAddress& to, NumberSequence nakNumber);
    bool sendFrame(const Frame& frame);

    void notifyNAK(const Frame& frame);
    void notifyACK(const Frame& frame, NumberSequence piggybackAck);

    void transmissionTimeout(size_t timerID, NumberSequence numberData);
    void ackTimeout(size_t timerID, NumberSequence numberData);

    size_t startAckTimer(size_t existingTimerID, NumberSequence ackNumber);
    void stopAckTimer(size_t timerID);
    void notifyStopAckTimers(const MACAddress& to);

    size_t startTimeoutTimer(NumberSequence number);

    Event getNextSendingEvent();
    Event getNextReceivingEvent();

    MACAddress arp(const Packet& p) const; // Retourne la MACAddress de destination du packet
    bool canReceiveDataFromPhysicalLayer(const Frame& data) const;

public:
    LinkLayer(NetworkDriver* driver, const Configuration& config);
    ~LinkLayer();

    const MACAddress& getMACAddress() const;

    void start();
    void stop();

    bool dataReady() const;
    Frame getNextData();

    bool dataReceived() const;
    void receiveData(Frame data);

};

#endif //_COMPUTER_DRIVER_LAYER_LINK_LAYER_H_
